/* uefifind.h

Copyright (c) 2015, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#ifndef UEFIFIND_H
#define UEFIFIND_H

#include <iterator>
#include <set>

#include "../common/basetypes.h"
#include "../common/ustring.h"
#include "../common/filesystem.h"
#include "../common/ffsparser.h"
#include "../common/ffs.h"
#include "../common/utility.h"

class UEFIFind {
public:
    explicit UEFIFind();
    ~UEFIFind();

    // Reads and parses the image. A deep search also goes into the data that doesn't lead to UEFI PI, such as ME
    // firmware, NVRAM stores and the FIT, which stay whole otherwise
    USTATUS init(const UString & path, const bool deep = false);
    USTATUS find(const UINT8 mode, const bool count, const UString & hexPattern, UString & result,
                 const bool sections = false);

private:
    USTATUS findFileRecursive(const UModelIndex index, const UString & hexPattern, const UINT8 mode,
                              std::set<std::pair<UModelIndex, UModelIndex>> & files, const bool sections);

    FfsParser* ffsParser;
    TreeModel* model;
    bool initDone;
};

#endif // UEFIFIND_H
