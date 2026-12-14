/* nvramparser.h

Copyright (c) 2016, Nikolaj Schlej. All rights reserved.

This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php.

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#ifndef NVRAMPARSER_H
#define NVRAMPARSER_H

#include "basetypes.h"
#include "ustring.h"
#include "ubytearray.h"
#include "messages.h"
#include "treemodel.h"
#include "ffsparser.h"

class NvramParser {
public:
    NvramParser(TreeModel* treeModel, FfsParser* parser) : model(treeModel), ffsParser(parser) { }

    // Finds the stores in a volume or in a store that holds others
    USTATUS parseNvramVolumeBody(const UModelIndex & index);

private:
    void addOtherData(const UModelIndex & index, const UByteArray & data, const UINT32 start, const UINT32 end);
    // Parses the volume at the offset and returns the size of its item, or 0 if its header is damaged
    UINT32 parseVolume(const UModelIndex & index, const UByteArray & data, const UINT32 offset,
                       const UINT64 length);

    TreeModel* model;
    FfsParser* ffsParser;
};
#endif // NVRAMPARSER_H
