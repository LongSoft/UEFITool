/* lenovo_vpd.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of Lenovo's vital product data, called through the table of formats.
 */

#include "lenovo_vpd.h"

#include <algorithm>
#include <cstring>

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"

// The block is blank behind its fields, so at the end of a volume it can be shorter
UINT32 lenovoVpdSize(RawAreaSearch & search, const UINT32 offset)
{
    LENOVO_VPD vpd;
    if (!search.reader.read(offset, vpd) || memcmp(vpd.Text, LENOVO_VPD_TEXT, sizeof(vpd.Text)) != 0)
        return 0;
    return (UINT32)std::min(search.reader.size() - offset, (UINT64)LENOVO_VPD_SIZE);
}

USTATUS parseLenovoVpd(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                       const UModelIndex & parent)
{
    LENOVO_VPD vpd;
    if (!ByteReader(data).read(0, vpd))
        return U_INVALID_PARAMETER;
    const UString biosId = fieldText(vpd.BiosId, sizeof(vpd.BiosId));
    const UString controllerId = fieldText(vpd.ControllerFirmwareId, sizeof(vpd.ControllerFirmwareId));

    ItemInfo info;
    if (!biosId.isEmpty())
        info.text("BIOS ID", biosId);
    if (!controllerId.isEmpty())
        info.text("Controller firmware ID", controllerId);
    context.model->addItem(localOffset, Types::VendorData, Subtypes::LenovoVendorData,
                           UString("Lenovo vital product data"), biosId, info.toString(), UByteArray(), data,
                           UByteArray(), fixedStateInRawArea(context.model, parent), parent);
    return U_SUCCESS;
}
