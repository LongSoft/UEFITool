/* ami_microcode_table.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.
 */

#include "ami_microcode_table.h"

#include <vector>

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"

UINT32 amiMicrocodeTableSize(RawAreaSearch & search, const UINT32 offset)
{
    AMI_MICROCODE_TABLE table;
    if (!search.reader.read(offset, table) || table.Signature != AMI_MICROCODE_TABLE_SIGNATURE)
        return 0;
    const bool known = table.Revision == AMI_MICROCODE_TABLE_REVISION && table.TableSize == sizeof(table);
    const bool reservedIsClear = table.Reserved0 == 0 && table.Reserved1 == 0;
    return known && reservedIsClear ? (UINT32)sizeof(table) : 0;
}

USTATUS parseAmiMicrocodeTable(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                               const UModelIndex & parent)
{
    AMI_MICROCODE_TABLE table;
    if (!ByteReader(data).read(0, table))
        return U_INVALID_PARAMETER;

    const bool isIntel = table.CpuVendor == AMI_MICROCODE_TABLE_CPU_INTEL;
    const UString vendor = isIntel ? UString("Intel") : UString();
    const std::vector<const char*> flagNames(1, "boot block");
    ItemInfo info;
    info.number("Revision", table.Revision);
    info.bits("Flags", table.Flags, flagNames, 2);
    info.named("CPU vendor", table.CpuVendor, vendor);
    info.hex("Microcode alignment", table.Alignment);
    context.model->addItem(localOffset, Types::AmiMicrocodeTable, 0, UString("Microcode patch description table"),
                           UString(), info.toString(), data, UByteArray(), UByteArray(),
                           fixedStateInRawArea(context.model, parent), parent);
    return U_SUCCESS;
}
