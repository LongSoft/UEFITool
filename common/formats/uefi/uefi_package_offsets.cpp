/* uefi_package_offsets.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of the offsets of strings and forms in drivers.
 */

#include "uefi_package_offsets.h"

#include <cinttypes>
#include <vector>

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../utility.h"

extern const UByteArray STRING_PACKAGES_GUID("\xE0\xC5\x13\x89\xF6\x33\x86\x4D\x9B\xF1\x43\xEF\x89\xFC\x06\x66",
                                             16);
extern const UByteArray FORM_PACKAGES_GUID("\xB4\x7C\xBC\xD0\x47\x6A\x5F\x49\xAA\x11\x71\x07\x46\xDA\x06\xA2", 16);

// Drivers have one record for each of their files with forms, and no known one has 20
static const size_t MAX_RECORDS = 64;

bool addPackageOffsets(ParserContext & context, const UModelIndex & index)
{
    const UByteArray data = context.model->body(index);
    const size_t count = (size_t)data.size() / sizeof(PACKAGE_OFFSET_RECORD);
    if (count == 0 || count > MAX_RECORDS || data.size() % sizeof(PACKAGE_OFFSET_RECORD) != 0)
        return false;

    const ByteReader reader(data);
    std::vector<UString> strings;
    std::vector<UString> forms;
    for (size_t i = 0; i < count; i++) {
        PACKAGE_OFFSET_RECORD record;
        const UINT32 offset = (UINT32)(i * sizeof(record));
        if (!reader.read(offset, record))
            return false;
        const UByteArray kind = data.mid((int)offset, sizeof(record.Kind));
        const UString packagesOffset = usprintf("%" PRIX64 "h", record.Offset);
        if (kind == STRING_PACKAGES_GUID)
            strings.push_back(packagesOffset);
        else if (kind == FORM_PACKAGES_GUID)
            forms.push_back(packagesOffset);
        else
            return false;
    }

    ItemInfo info;
    if (!strings.empty())
        info.numbers("Offsets of strings in the driver", strings);
    if (!forms.empty())
        info.numbers("Offsets of forms in the driver", forms);
    context.model->addInfoLine(index, info.lines());
    return true;
}
