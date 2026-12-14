/* ami_firmware_id.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of the firmware ID of AMI firmware.
 */

#include "ami_firmware_id.h"

#include "../../bytereader.h"
#include "../../ffs.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"

// What follows the header in a kind of firmware ID. Only the vendor's version is in front of the build time
struct FirmwareIdKind {
    UINT8 version;
    UINT16 size;
    bool hasVendorVersion;
    bool hasAcpiIds;
    bool hasLicense;
};

// The two sizes of 136 and 121 bytes end with zeros of unknown meaning
static const FirmwareIdKind firmwareIdKinds[] = {
    { 2, 51, false, false, false }, { 3, 67, false, true, false }, { 3, 70, true, false, false },
    { 4, 120, false, true, true },  { 4, 136, false, true, true }, { 5, 121, false, true, true },
};

static const FirmwareIdKind* kindOf(const AMI_FIRMWARE_ID_HEADER & header)
{
    for (const FirmwareIdKind & kind : firmwareIdKinds) {
        if (header.Version == kind.version && header.Size == kind.size)
            return &kind;
    }
    return nullptr;
}

UINT32 amiFirmwareIdSize(RawAreaSearch & search, const UINT32 offset)
{
    AMI_FIRMWARE_ID_HEADER header;
    if (!search.reader.read(offset, header) || !kindOf(header) || !search.reader.fits(offset, header.Size))
        return 0;
    return header.Size;
}

static void addVersion(const char* label, const CHAR8* major, const CHAR8* minor, ItemInfo & info)
{
    const UINT32 size = AMI_FIRMWARE_ID_VERSION_SIZE;
    info.text(label, paddedString(major, size) + UString(".") + paddedString(minor, size));
}

static void addBuildTime(const AMI_FIRMWARE_ID_TIME & time, ItemInfo & info)
{
    const UINT8 lastMonth = 12;
    const UINT8 lastDay = 31;
    if (time.Month < 1 || time.Month > lastMonth || time.Day < 1 || time.Day > lastDay)
        return;
    info.text("Build time",
              usprintf("%02u.%02u.%04u %02u:%02u:%02u", time.Day, time.Month, time.Year, time.Hour, time.Minute,
                       time.Second));
}

// Reads the part at the offset, and moves the offset behind it
template <typename Part> static bool readPart(const ByteReader & reader, UINT32 & offset, Part & part)
{
    const UINT32 partOffset = offset;
    offset += (UINT32)sizeof(part);
    return reader.read(partOffset, part);
}

USTATUS parseAmiFirmwareId(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                           const UModelIndex & parent)
{
    const ByteReader reader(data);
    UINT32 offset = 0;
    AMI_FIRMWARE_ID_HEADER header;
    if (!readPart(reader, offset, header))
        return U_INVALID_STORE;
    const FirmwareIdKind* kind = kindOf(header);
    if (!kind)
        return U_INVALID_STORE;

    const UString tag = paddedString(header.Tag, sizeof(header.Tag));
    const EFI_GUID guid = header.Guid;
    ItemInfo info;
    info.number("Version", header.Version);
    info.text("BIOS tag", tag);
    info.text("GUID", guidToUString(guid, false));
    addVersion("Core version", header.CoreMajorVersion, header.CoreMinorVersion, info);
    addVersion("Project version", header.ProjectMajorVersion, header.ProjectMinorVersion, info);

    CHAR8 vendorVersion[AMI_FIRMWARE_ID_VENDOR_VERSION_SIZE];
    if (kind->hasVendorVersion && readPart(reader, offset, vendorVersion))
        info.text("Vendor version", paddedString(vendorVersion, sizeof(vendorVersion)));
    AMI_FIRMWARE_ID_TIME time;
    if (readPart(reader, offset, time))
        addBuildTime(time, info);
    AMI_FIRMWARE_ID_ACPI acpi;
    if (kind->hasAcpiIds && readPart(reader, offset, acpi)) {
        info.text("ACPI OEM ID", paddedString(acpi.OemId, sizeof(acpi.OemId)));
        info.text("ACPI OEM table ID", paddedString(acpi.OemTableId, sizeof(acpi.OemTableId)));
    }
    AMI_FIRMWARE_ID_LICENSE license;
    if (kind->hasLicense && readPart(reader, offset, license)) {
        const UINT32 dataSize = sizeof(license) - sizeof(license.DataSize);
        const bool isEmpty = isFilledWith(reader, offset - dataSize, dataSize, ERASED_BYTE);
        const UString key = paddedString(license.ProductKey, sizeof(license.ProductKey));
        const UString shownKey = isEmpty ? UString("not set") : key;
        info.text("Windows product key", shownKey);
    }

    context.model->addItem(localOffset, Types::AmiFirmwareId, 0, UString("AMI firmware ID"), tag, info.lines(),
                           data, UByteArray(), UByteArray(), fixedStateInRawArea(context.model, parent), parent);
    return U_SUCCESS;
}
