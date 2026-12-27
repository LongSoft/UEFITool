/* names.h

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#ifndef NAMES_H
#define NAMES_H

#include <string>

#include "../basetypes.h"

// The fixed names of UTEF for types and subtypes of items. utef.schema.json lists them for other programs

// NULL for a number that is no type of an item
const char* utefTypeName(const UINT8 type);

// 0 for a name that no type has
UINT8 utefTypeOfName(const std::string & name);

// NULL for a type without subtypes, and "unknown" for a subtype without a name
const char* utefSubtypeName(const UINT8 type, const UINT8 subtype);

// Whether the type has a subtype with this name, and which one
bool utefSubtypeOfName(const UINT8 type, const std::string & name, UINT8 & subtype);

// How the body of an item is packed, by one of COMPRESSION_ALGORITHM_. NULL if it isn't
const char* utefPackingName(const UINT8 algorithm);

#endif // NAMES_H
