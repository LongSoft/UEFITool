/* meparser.h

Copyright (c) 2016, Nikolaj Schlej. All rights reserved.

This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php.

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#ifndef MEPARSER_H
#define MEPARSER_H

#include <vector>

#include "basetypes.h"
#include "ustring.h"
#include "ubytearray.h"
#include "messages.h"
#include "treemodel.h"
#include "ffsparser.h"
#include "me.h"

#include "crypto/sha2.h"

class MeParser {
public:
    // Default constructor and destructor
    MeParser(TreeModel* treeModel, FfsParser* parser) : model(treeModel), ffsParser(parser) { }
    ~MeParser() { }

    // ME parsing
    USTATUS parseMeRegionBody(const UModelIndex & index);
    USTATUS parseOsseRegionBody(const UModelIndex & index);

private:
    TreeModel* model;
    FfsParser* ffsParser;

    USTATUS parseIfwi16Region(const UByteArray & region, const UModelIndex & parent, UModelIndex & index,
                              UString & meVersion);
    USTATUS parseIfwi17Region(const UByteArray & region, const UModelIndex & parent, UModelIndex & index,
                              UString & meVersion);
};
#endif // MEPARSER_H
