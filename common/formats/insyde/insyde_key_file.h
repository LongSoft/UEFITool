/* insyde_key_file.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The file with the keys that Insyde's firmware verifies updates with.
 */

#ifndef INSYDE_KEY_FILE_H
#define INSYDE_KEY_FILE_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;

extern const UByteArray INSYDE_KEY_FILE_GUID; // A78F3C36-F878-4B6B-B1D6-7E2F27C09A20

// Parses the body of the file. Adds nothing to the tree and fails if something in it is no key
USTATUS parseInsydeKeyFile(ParserContext & context, const UModelIndex & index);

#endif // INSYDE_KEY_FILE_H
