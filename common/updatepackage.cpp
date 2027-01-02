/* updatepackage.cpp

 Copyright (c) 2027, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Vendors' update packages, which hold the firmware in parts instead of as an image.
 */

#include "updatepackage.h"

#include "formats/ami/ami_bios_guard_package.h"
#include "records.h"
#include "types.h"

bool isUpdatePackage(const TreeModel & model, const UModelIndex & index)
{
    return index.isValid() && model.type(index) == Types::AmiBiosGuardPackage;
}

bool placeInPackage(const TreeModel & model, const UModelIndex & item, const UINT32 offset, UINT64 & place)
{
    place = offset;
    for (UModelIndex current = item; current.isValid(); current = model.parent(current)) {
        PACKAGE_PART_RECORD record = { };
        if (model.record(current, record)) {
            place += record.address;
            return (record.flags & PackagePartFlags::HasAddress) != 0;
        }
        if (model.holdsUnpackedData(current))
            return false;
        place += model.offset(current);
    }
    return false;
}

USTATUS parseUpdatePackage(ParserContext & context, const UByteArray & file, UModelIndex & index)
{
    return parseAmiBiosGuardPackage(context, file, index);
}
