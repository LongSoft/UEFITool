/* uefi_acpi.h

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHWARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.
*/

#ifndef UEFI_ACPI_H
#define UEFI_ACPI_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;

// Make sure we use right packing rules
#pragma pack(push, 1)

// The header every ACPI system description table starts with, except FACS, whose header has the same signature
// and length but no checksum or OEM fields. The table's bytes, checksum included, add up to zero.
typedef struct EFI_ACPI_DESCRIPTION_HEADER_ {
    CHAR8 Signature[4];
    LE_UINT32 Length;
    UINT8 Revision;
    UINT8 Checksum;
    CHAR8 OemId[6];
    CHAR8 OemTableId[8];
    LE_UINT32 OemRevision;
    CHAR8 CreatorId[4];
    LE_UINT32 CreatorRevision;
} EFI_ACPI_DESCRIPTION_HEADER;

// Restore previous packing rules
#pragma pack(pop)

// Any four capital letters, digits or '!' make a signature, not a list of known ones, because many tables in use
// are OEM tables the spec only reserves a name for. Other structures that start with a 4CC and their length, such
// as "$BDR", stay raw data. Inline, as brute-force searches check the characters at every offset
inline bool acpiSignatureCharValid(const CHAR8 c)
{
    const bool letter = c >= 'A' && c <= 'Z';
    const bool digit = c >= '0' && c <= '9';
    return letter || digit || c == '!';
}

inline bool acpiSignatureValid(const CHAR8* signature)
{
    for (int i = 0; i < 4; i++) {
        if (!acpiSignatureCharValid(signature[i]))
            return false;
    }
    return true;
}

// Adds the ACPI table that fills a raw section or raw file as its child
USTATUS parseAcpiTableBody(ParserContext & context, const UModelIndex & index);
// Adds the ACPI table that fills the given bytes as a child of parent, at localOffset in its data
USTATUS parseAcpiTable(ParserContext & context, const UByteArray & table, const UINT32 localOffset,
                       const UModelIndex & parent, UModelIndex & index);

#endif // UEFI_ACPI_H
