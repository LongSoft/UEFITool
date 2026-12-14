/* resolver.cpp

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#include "resolver.h"

bool resolvePhysicalAddress(const TreeModel* model, const UModelIndex & from, const UINT64 address,
                            ReferenceTarget & target)
{
    // The nearest mapping above counts, and decompressed data on the way has no address to map
    for (UModelIndex index = from; index.isValid(); index = index.parent()) {
        if (!model->inImage(index))
            return false;
        ADDRESS_MAPPING_RECORD mappingRecord;
        if (!model->record(index, mappingRecord))
            continue;
        if (address < mappingRecord.addressDiff || address >= 0x100000000ULL)
            return false;
        const UINT64 base = (UINT64)model->base(index) + (address - mappingRecord.addressDiff);
        if (base > 0xFFFFFFFFULL)
            return false;
        const UModelIndex item = model->findByBase((UINT32)base, index);
        if (!item.isValid() || item == index)
            return false;
        target.item = item;
        target.offset = (UINT32)(base - model->base(item));
        return true;
    }
    return false;
}

bool resolveReference(const TreeModel* model, const UModelIndex & source, const REFERENCE_RECORD & reference,
                      ReferenceTarget & target)
{
    switch (reference.encoding) {
        case ReferenceEncodings::PhysicalAddress:
            return resolvePhysicalAddress(model, source, reference.value, target);
        default: return false;
    }
}
