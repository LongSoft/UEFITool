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
#include "formats/ami/ami_nvar.h"
#include "parsercontext.h"

// Parses the body of an item as the stores of an NVRAM volume, or of a store that holds others
USTATUS parseNvramStores(ParserContext & context, const UModelIndex & index);
// Parses the body of an item as an NVAR store, or only partSize bytes of it from partOffset on
USTATUS parseNvarStore(ParserContext & context, const UModelIndex & index, const UINT32 partOffset = 0,
                       const UINT32 partSize = NVAR_WHOLE_BODY);
#endif // NVRAMPARSER_H
