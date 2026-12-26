/* fitentries.cpp

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#include "fitentries.h"

#include "bytereader.h"
#include "formats/intel/intel_fit.h"
#include "utility.h"

// The unit of the sizes that entries state
static const UINT32 FIT_SIZE_UNIT = 0x10;

static UByteArray bytesOf(const INTEL_FIT_ENTRY & entry)
{
    return UByteArray(reinterpret_cast<const char*>(&entry), (int)sizeof(entry));
}

void describeMicrocode(UByteArray & entry, const UByteArray & update)
{
    INTEL_FIT_ENTRY fields = { };
    if (!ByteReader(entry).read(0, fields))
        return;
    const UINT32 size = (UINT32)update.size();
    if (fields.Size != 0)
        fields.Size = size / FIT_SIZE_UNIT;
    if (fields.ChecksumValid != 0)
        fields.Checksum = calculateChecksum8(reinterpret_cast<const UINT8*>(update.constData()), size);
    entry = bytesOf(fields);
}

size_t dropUnusedEntries(std::vector<UByteArray> & entries, const size_t count)
{
    size_t dropped = 0;
    for (size_t i = entries.size(); i > 0 && entries.size() > count; i--) {
        INTEL_FIT_ENTRY fields = { };
        if (!ByteReader(entries[i - 1]).read(0, fields) || fields.Type != INTEL_FIT_TYPE_EMPTY)
            continue;
        entries.erase(entries.begin() + (std::ptrdiff_t)(i - 1));
        dropped++;
    }
    return dropped;
}

UByteArray fitHeaderFor(const UByteArray & header, const size_t count)
{
    INTEL_FIT_ENTRY fields = { };
    if (!ByteReader(header).read(0, fields))
        return header;
    fields.Size = (UINT32)count + 1;
    return bytesOf(fields);
}
