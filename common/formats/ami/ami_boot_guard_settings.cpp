/* ami_boot_guard_settings.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of the settings from which the build of AMI firmware makes the manifests of Boot Guard.
 */

#include "ami_boot_guard_settings.h"

#include <cstring>

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"

// Where the path of the script starts in the settings of a version. It ends them
struct SettingsLayout {
    UINT8 version;
    UINT32 scriptOffset;
};

static const SettingsLayout settingsLayouts[] = { { 1, 0x110 }, { 3, 0x115 }, { 4, 0x12F } };

static bool hasSignature(const CHAR8* signature, const char* expected)
{
    return std::memcmp(signature, expected, AMI_BOOT_GUARD_SIGNATURE_SIZE) == 0;
}

// Reads the settings at the offset. Returns the layout of their version, or NULL if they aren't whole or known
static const SettingsLayout* readSettings(const ByteReader & reader, const UINT32 offset,
                                          AMI_BOOT_GUARD_SETTINGS & settings)
{
    const bool isKnownKind = reader.read(offset, settings)
        && (hasSignature(settings.Signature, AMI_BOOT_GUARD_SETTINGS_PRIMARY)
            || hasSignature(settings.Signature, AMI_BOOT_GUARD_SETTINGS_BACKUP));
    if (!isKnownKind)
        return nullptr;
    for (const SettingsLayout & layout : settingsLayouts) {
        if (settings.Version == layout.version
            && reader.fits(offset, (UINT64)layout.scriptOffset + AMI_BOOT_GUARD_SCRIPT_SIZE))
            return &layout;
    }
    return nullptr;
}

static bool isEndMark(const ByteReader & reader, const UINT32 offset)
{
    const AMI_BOOT_GUARD_END expected = { { '_', 'B', 'T', 'G', 'T', 'A', 'I', 'L' }, { 0, 0, 0 } };
    AMI_BOOT_GUARD_END end;
    return reader.read(offset, end) && std::memcmp(&end, &expected, sizeof(end)) == 0;
}

UINT32 amiBootGuardSettingsSize(RawAreaSearch & search, const UINT32 offset)
{
    AMI_BOOT_GUARD_SETTINGS settings;
    const SettingsLayout* layout = readSettings(search.reader, offset, settings);
    if (!layout)
        return 0;
    const UINT32 size = layout->scriptOffset + AMI_BOOT_GUARD_SCRIPT_SIZE;
    if (isEndMark(search.reader, offset + size))
        return size + (UINT32)sizeof(AMI_BOOT_GUARD_END);
    return size;
}

static void addRange(const char* label, const UINT32 address, const UINT32 size, ItemInfo & info)
{
    if (address == 0 && size == 0)
        info.text(label, UString("not set"));
    else
        info.text(label, usprintf("%08Xh, %Xh bytes", address, size));
}

USTATUS parseAmiBootGuardSettings(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                                  const UModelIndex & parent)
{
    AMI_BOOT_GUARD_SETTINGS settings;
    const SettingsLayout* layout = readSettings(ByteReader(data), 0, settings);
    if (!layout)
        return U_INVALID_STORE;

    ItemInfo info;
    info.number("Version", settings.Version);
    info.hex("Boot policy version", settings.PolicyVersion, 2);
    info.hex("PBET value", settings.PbetValue, 2);
    info.hex("IBB flags", settings.IbbFlags, 8);
    info.hex("MCH BAR", settings.MchBar, 8);
    info.hex("VT-d BAR", settings.VtdBar, 8);
    addRange("Boot block", settings.BootBlockAddress, settings.BootBlockSize, info);
    if (settings.IbbAddress == 0)
        info.text("IBB start", UString("not set"));
    else
        info.hex("IBB start", settings.IbbAddress, 8);
    addRange("Further range", settings.FurtherAddress, settings.FurtherSize, info);
    info.hex("ACPI base offset", settings.AcpiBase);
    info.hex("Power management base", settings.PowerManagementBase, 8);
    const UINT32 size = layout->scriptOffset + AMI_BOOT_GUARD_SCRIPT_SIZE;
    const UString script = paddedString(data.constData() + layout->scriptOffset, AMI_BOOT_GUARD_SCRIPT_SIZE);
    const UString shownScript = script.isEmpty() ? UString("not set") : script;
    info.text("Signing script", shownScript);

    UINT8 subtype = Subtypes::PrimaryAmiBootGuardSettings;
    if (hasSignature(settings.Signature, AMI_BOOT_GUARD_SETTINGS_BACKUP))
        subtype = Subtypes::BackupAmiBootGuardSettings;
    const UINT32 headerSize = (UINT32)sizeof(settings);
    context.model->addItem(localOffset, Types::AmiBootGuardSettings, subtype, UString("AMI Boot Guard settings"),
                           UString(), info.lines(), data.left(headerSize), data.mid(headerSize, size - headerSize),
                           data.mid(size), parent);
    return U_SUCCESS;
}
