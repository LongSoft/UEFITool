/* dell_component_list.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Dell's list of the firmware components of the machine, with their versions.
 */

#ifndef DELL_COMPONENT_LIST_H
#define DELL_COMPONENT_LIST_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;

// The file whose raw section holds the list
extern const UByteArray DELL_COMPONENT_LIST_FILE_GUID; // F9538723-8852-4A1A-BB8D-439947891214

// The first field holds this in every image known; a record with another value may be laid out otherwise
#define DELL_COMPONENT_FIRST_FIELD   1
#define DELL_COMPONENT_VERSION_PARTS 4
// How a part of the version is written
#define DELL_COMPONENT_NUMBER_PART 'N' // A decimal number
#define DELL_COMPONENT_LETTER_PART 'A' // A digit of base 36, where 10 is A
#define DELL_COMPONENT_UNUSED_PART ' '
#define DELL_COMPONENT_LETTER_BASE 36

// Make sure we use right packing rules
#pragma pack(push, 1)

// The name follows in UCS-2, with a zero at its end, and the next record follows the name
typedef struct DELL_COMPONENT_HEADER_ {
    LE_UINT32 FirstField;
    EFI_GUID Guid;
    LE_UINT16 Version[DELL_COMPONENT_VERSION_PARTS];
    CHAR8 VersionKinds[DELL_COMPONENT_VERSION_PARTS]; // How each part is written
    LE_UINT16 NameLength;                             // In characters, without the zero
} DELL_COMPONENT_HEADER;

// Restore previous packing rules
#pragma pack(pop)

// Shows the records that fill the raw section as components, or nothing if they don't fill it
USTATUS parseDellComponentList(ParserContext & context, const UModelIndex & index);

#endif // DELL_COMPONENT_LIST_H
