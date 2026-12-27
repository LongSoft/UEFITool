/* lenovo_lenv_names.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of Lenovo's LENV stores, called through the table of formats.
 */

#include "lenovo_lenv.h"

#include "../../utility.h"

namespace {

struct NamedRecord {
    UINT16 number;
    const char* name;
};

// C20E5755-1169-4C56-A48A-9824AB43xxxx, whose last two bytes are the number of a record
const UByteArray LENV_NUMBERED_RECORDS_GUID("\x55\x57\x0E\xC2\x69\x11\x56\x4C\xA4\x8A\x98\x24\xAB\x43", 14);
// 16A941F9-4972-44F6-A8D9-B18232DFE1F4
const UByteArray LENV_BOARD_UID_GUID("\xF9\x41\xA9\x16\x72\x49\xF6\x44\xA8\xD9\xB1\x82\x32\xDF\xE1\xF4", 16);
// 64448F46-6E23-4288-9349-FDD887C40DE1
const UByteArray LENV_RECOVERY_GUID("\x46\x8F\x44\x64\x23\x6E\x88\x42\x93\x49\xFD\xD8\x87\xC4\x0D\xE1", 16);

const NamedRecord namedRecords[] = {
    { 0x0000, "Product name" },
    { 0x0001, "Project name" },
    { 0x0002, "Machine type and model" },
    { 0x0003, "Serial number" },
    { 0x0004, "Lenovo serial number" },
    { 0x0005, "System UUID" },
    { 0x0006, "Brand type" },
    { 0x0007, "Keyboard ID" },
    { 0x0008, "EPA ID" },
    { 0x0009, "Function flags" },
    { 0x000A, "Customer" },
    { 0x000B, "Family name" },
    { 0x000C, "Asset tag" },
    { 0x000D, "SKU number" },
    { 0x000E, "OS license info" },
    { 0x000F, "OS part number" },
    { 0x0010, "OS descriptor" },
    { 0x0100, "MSDM data" },
    { 0x0101, "OEM activation 2 data" },
    { 0x0102, "SLIC marker" },
    { 0x0200, "Supervisor password" },
    { 0x0201, "User password" },
    { 0x0300, "Computrace data" },
    { 0x0400, "Windows 8 defaults" },
    { 0x0401, "Legacy OS defaults" },
    { 0x0500, "Configuration flags" },
    { 0x0600, "Manufacturing flag" },
    { 0x0A00, "LSE upload flag" },
    { 0x0A01, "LSE switch" },
    { 0x0B00, "Product key ID" },
    { 0x0D00, "Manufacturing mode flag" },
    { 0x0E00, "Computrace message flag" },
    { 0x0F00, "ODM project name" },
    { 0x1000, "MAC address pass-through" },
    { 0x1100, "TPM lock flag" },
    { 0x1200, "Country code" },
};

}

UString lenvRecordName(const EFI_GUID & guid)
{
    const UByteArray bytes(reinterpret_cast<const char*>(&guid), (int)sizeof(guid));
    if (bytes == LENV_BOARD_UID_GUID)
        return UString("Mainboard UID");
    if (bytes == LENV_RECOVERY_GUID)
        return UString("OneKey Recovery data");
    const int familySize = LENV_NUMBERED_RECORDS_GUID.size();
    if (bytes.left(familySize) != LENV_NUMBERED_RECORDS_GUID)
        return UString();
    const UINT16 number = bigEndian16(reinterpret_cast<const UINT8*>(bytes.constData()) + familySize);
    for (const NamedRecord & record : namedRecords) {
        if (record.number == number)
            return UString(record.name);
    }
    return UString();
}
