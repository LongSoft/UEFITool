/* hp_version_block.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of HP's version block, called through the table of formats.
 */

#include "hp_version_block.h"

#include <cstddef>
#include <vector>

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../messages.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"

UINT32 hpVersionBlockSize(RawAreaSearch & search, const UINT32 offset)
{
    HP_VERSION_BLOCK block;
    if (!search.reader.read(offset, block)
        || block.Version[2] != '.'
        || fieldText(block.Version, sizeof(block.Version)).length() != sizeof(block.Version))
        return 0;
    if (fieldText(block.BoardId, sizeof(block.BoardId)).isEmpty()
        || !isFilledWith(search.reader, (UINT64)offset + offsetof(HP_VERSION_BLOCK, Zeros), sizeof(block.Zeros),
                         0))
        return 0;
    return sizeof(block);
}

// The checksum covers the volume from its start to the end of the block, which is the end of the volume in
// every image. A signed volume has none
static bool addChecksum(ParserContext & context, ItemInfo & info, const HP_VERSION_BLOCK & block,
                        const UINT32 localOffset, const UModelIndex & parent)
{
    TreeModel* model = context.model;
    UModelIndex volume = parent;
    UINT64 end = (UINT64)localOffset + sizeof(block);
    while (volume.isValid() && model->type(volume) != Types::Volume && !model->holdsUnpackedData(volume)) {
        end += model->offset(volume);
        volume = model->parent(volume);
    }
    if (!volume.isValid() || model->type(volume) != Types::Volume) {
        info.notVerified("Checksum", "the block isn't in a volume");
        return true;
    }
    const UINT64 volumeSize = (UINT64)model->header(volume).size() + (UINT64)model->body(volume).size();
    if (end % sizeof(UINT32) != 0 || end > volumeSize) {
        info.notVerified("Checksum", "the block doesn't end on a word of its volume");
        return true;
    }
    const UINT32 summedSize = (UINT32)(end - sizeof(UINT32));
    if (!context.takeHashingBudget(summedSize)) {
        info.notVerified("Checksum", "there is too much to sum up");
        return true;
    }
    const UByteArray volumeData = model->header(volume) + model->body(volume);
    std::vector<UINT8> bytes;
    (void)ByteReader(volumeData).readArray(0, summedSize, bytes); // Fits, as it was compared before
    const UINT32 computed = calculateChecksum32(reinterpret_cast<const UINT32*>(&bytes[0]), (UINT32)bytes.size());
    if (block.Checksum == HP_VERSION_CHECKSUM_NOT_SET && computed != HP_VERSION_CHECKSUM_NOT_SET) {
        info.text("Checksum", UString("not set"));
        return true;
    }
    info.checksum("Checksum", block.Checksum, computed, 8);
    return block.Checksum == computed;
}

USTATUS parseHpVersionBlock(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                            const UModelIndex & parent)
{
    HP_VERSION_BLOCK block;
    if (!ByteReader(data).read(0, block))
        return U_INVALID_PARAMETER;
    const UString version = fieldText(block.Version, sizeof(block.Version));

    ItemInfo info;
    info.text("Version", version);
    info.text("Board ID", fieldText(block.BoardId, sizeof(block.BoardId)));
    const bool valid = addChecksum(context, info, block, localOffset, parent);
    const UModelIndex index =
        context.model->addItem(localOffset, Types::HpVersionBlock, 0, UString("HP version block"), version,
                               info.toString(), UByteArray(), data, UByteArray(), parent);
    if (!valid)
        context.msgError(HpMessages::VersionBlockChecksumInvalid,
                         UString("Checksum of the HP version block is invalid"), index);
    return U_SUCCESS;
}
