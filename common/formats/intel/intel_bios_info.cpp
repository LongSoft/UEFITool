/* intel_bios_info.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.
 */

#include "intel_bios_info.h"

#include <cstddef>
#include <vector>

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../records.h"
#include "../../types.h"
#include "../../utility.h"
#include "intel_fit.h"

// The size of the table at the offset, or 0 if it only looks like one: code that searches for the table has its
// signature too
static UINT32 biosInfoTableSize(const UByteArray & data, const UINT32 offset)
{
    const ByteReader reader(data);
    BIOS_INFO_HEADER header;
    if (!reader.read(offset, header)
        || header.Reserved != 0
        || header.EntryCount == 0
        || header.EntryCount > BIOS_INFO_MAX_ENTRIES)
        return 0;
    const UINT32 size = sizeof(header) + header.EntryCount * (UINT32)sizeof(BIOS_INFO_ENTRY);
    if (!reader.fits(offset, size))
        return 0;
    return size;
}

bool findBiosInfoTable(const UByteArray & data, UINT32 & offset, UINT32 & size)
{
    const UByteArray signature(BIOS_INFO_SIGNATURE, BIOS_INFO_SIGNATURE_SIZE);
    for (int found = (int)data.indexOf(signature, (int)offset); found >= 0;
         found = (int)data.indexOf(signature, found + 1)) {
        size = biosInfoTableSize(data, (UINT32)found);
        if (size != 0) {
            offset = (UINT32)found;
            return true;
        }
    }
    return false;
}

static bool isUnusedEntry(const BIOS_INFO_ENTRY & entry)
{
    return entry.Type == INTEL_FIT_TYPE_HEADER && entry.Address == 0 && entry.Size == 0;
}

// What an entry lists. The parts of the BIOS itself all have the type of a startup module, and the attributes tell
// them apart
static UINT8 biosInfoEntrySubtype(const BIOS_INFO_ENTRY & entry)
{
    if (isUnusedEntry(entry))
        return Subtypes::UnusedBiosInfoEntry;
    switch (entry.Type) {
        case INTEL_FIT_TYPE_MICROCODE:               return Subtypes::MicrocodeBiosInfoEntry;
        case INTEL_FIT_TYPE_STARTUP_AC_MODULE:
        case INTEL_FIT_TYPE_DIAG_AC_MODULE:          return Subtypes::AcmBiosInfoEntry;
        case INTEL_FIT_TYPE_BOOT_GUARD_KEY_MANIFEST:
        case INTEL_FIT_TYPE_BOOT_GUARD_BOOT_POLICY:  return Subtypes::ManifestBiosInfoEntry;
        case INTEL_FIT_TYPE_PLATFORM_BOOT_POLICY:
        case INTEL_FIT_TYPE_TPM_POLICY:
        case INTEL_FIT_TYPE_BIOS_POLICY:
        case INTEL_FIT_TYPE_TXT_POLICY:              return Subtypes::PolicyBiosInfoEntry;
        case INTEL_FIT_TYPE_BIOS_STARTUP_MODULE:     break;
        default:                                     return Subtypes::UnknownBiosInfoEntry;
    }
    if (entry.Attributes & BIOS_INFO_NOT_IN_FIT)
        return Subtypes::NotInFitBiosInfoEntry;
    if (entry.Attributes & BIOS_INFO_POST_IBB)
        return Subtypes::PostIbbBiosInfoEntry;
    if (entry.Attributes & BIOS_INFO_NON_IBB)
        return Subtypes::UnknownBiosInfoEntry;
    return Subtypes::IbbBiosInfoEntry;
}

static UString biosInfoEntryInfo(const BIOS_INFO_ENTRY & entry)
{
    std::vector<const char*> attributes = { "not in FIT", NULL, NULL, NULL, "post-IBB", "non-IBB" };
    if (entry.Type == INTEL_FIT_TYPE_MICROCODE)
        attributes[4] = "whole region";

    UString typeName = intelFitEntryTypeName(entry.Type);
    if (isUnusedEntry(entry))
        typeName = UString("unused");

    ItemInfo info;
    info.named("Type", entry.Type, typeName, 2);
    info.bits("Attributes", entry.Attributes, attributes, 2);
    info.hex("Version", entry.Version, 4);
    info.size("Size", entry.Size);
    info.hex("Address", entry.Address, 16);
    return info.toString();
}

void parseBiosInfoTable(ParserContext & context, const UByteArray & table, const UINT32 localOffset,
                        const UModelIndex & parent)
{
    std::vector<BIOS_INFO_ENTRY> entries;
    const UINT32 headerSize = sizeof(BIOS_INFO_HEADER);
    const UINT32 count = ((UINT32)table.size() - headerSize) / (UINT32)sizeof(BIOS_INFO_ENTRY);
    (void)ByteReader(table).readArray(headerSize, count, entries);

    TreeModel* model = context.model;
    ItemInfo info;
    info.number("Entries", entries.size());
    const UModelIndex index =
        model->addItem(localOffset, Types::BiosInfoTable, 0, UString("BIOSIF table"), UString(), info.toString(),
                       table.left(headerSize), table.mid(headerSize), UByteArray(), parent);
    for (size_t i = 0; i < entries.size(); i++) {
        const BIOS_INFO_ENTRY & entry = entries[i];
        const UINT32 offset = headerSize + (UINT32)(i * sizeof(entry));
        UString name = intelFitEntryTypeName(entry.Type);
        if (isUnusedEntry(entry))
            name = intelFitEntryTypeName(INTEL_FIT_TYPE_EMPTY);
        const UModelIndex entryIndex = model->addItem(
            offset, Types::BiosInfoEntry, biosInfoEntrySubtype(entry), name, UString(), biosInfoEntryInfo(entry),
            table.mid(offset, sizeof(entry)), UByteArray(), UByteArray(), index);
        // The address of a part this BIOS doesn't have is 0
        if (entry.Address != 0) {
            context.deferReference(entryIndex, offsetof(BIOS_INFO_ENTRY, Address), sizeof(entry.Address),
                                   entry.Address, ReferenceEncodings::PhysicalAddress);
        }
    }
}
