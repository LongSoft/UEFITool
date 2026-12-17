/* smbios_table.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 A table of SMBIOS structures, which describe the machine to the OS.
 */

#ifndef SMBIOS_TABLE_H
#define SMBIOS_TABLE_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;

// The subtype of the section with the SMBIOS structures the firmware starts from, in AMI's file
// DAF4BF89-CE71-4917-B522-C89D32FBC59F
extern const UByteArray SMBIOS_STATIC_DATA_SECTION_GUID; // AB56DC60-0057-11DA-A8DB-000102EEE626

// Make sure we use right packing rules
#pragma pack(push, 1)

// The formatted area of a structure starts with this header. Behind the area are its strings, each with a zero
// at its end, and one more zero; a structure without strings has two zeros there
typedef struct SMBIOS_STRUCTURE_HEADER_ {
    UINT8 Type;
    UINT8 Length; // Of the formatted area, with this header
    LE_UINT16 Handle;
} SMBIOS_STRUCTURE_HEADER;

#define SMBIOS_INACTIVE       126
#define SMBIOS_END_OF_TABLE   127  // The last structure of a table
#define SMBIOS_FIRST_OEM      128  // The types from this one on are the vendor's own
#define SMBIOS_MAX_STRUCTURES 1024 // Far more than any table known has

// Restore previous packing rules
#pragma pack(pop)

// The types of structures whose fields have names
#define SMBIOS_BIOS        0
#define SMBIOS_SYSTEM      1
#define SMBIOS_BOARD       2
#define SMBIOS_CHASSIS     3
#define SMBIOS_OEM_STRINGS 11
#define SMBIOS_SYSTEM_UUID 0x08 // The offset of the UUID in the structure of the system

// The name of a type of structure, which is "SMBIOS structure" for a type that isn't defined
const char* smbiosTypeName(const UINT8 type);

// The name of a field of a structure, by which stores that change single fields name their records. A string of
// the OEM strings is an "OEM string", and a field without a name a "DMI record"
const char* smbiosFieldName(const UINT8 type, const UINT8 offset);

// A value as it reads: a text of printable characters, or else its bytes. One zero at the end, which AMI's DMI
// store keeps behind its texts, isn't part of a text
UString smbiosText(const UByteArray & value);

// The value of a field of a structure: the UUID of the system as one, and any other one as smbiosText reads it
UString smbiosValueText(const UINT8 type, const UINT8 offset, const UByteArray & value);

// Parses the body of the section. Adds nothing to the tree and fails if it doesn't start with a whole
// table, up to the structure that ends it
USTATUS parseSmbiosTable(ParserContext & context, const UModelIndex & index);

#endif // SMBIOS_TABLE_H
