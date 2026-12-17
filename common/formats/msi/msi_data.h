/* msi_data.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 What MSI keeps in PE32 sections besides images: packs of pictures, and the data of a board.
 */

#ifndef MSI_DATA_H
#define MSI_DATA_H

#include "../../basetypes.h"
#include "../../iteminfo.h"
#include "../../ubytearray.h"
#include "../../ustring.h"

// Make sure we use right packing rules
#pragma pack(push, 1)

#define MSI_DATA_SIGNATURE      "$MsI$"
#define MSI_DATA_SIGNATURE_SIZE 5

// A pack of pictures counts them behind the signature, and has this in front of each
typedef struct MSI_PICTURE_HEADER_ {
    LE_UINT16 Number; // From 1
    LE_UINT32 Size;
} MSI_PICTURE_HEADER;

// The data of a board has its name behind seven bytes and a zero
#define MSI_BOARD_NAME_OFFSET     0x0D
#define MSI_BOARD_NAME_SIZE       0x10
#define MSI_BOARD_NAME_START      "ms"
#define MSI_BOARD_NAME_START_SIZE 2

// Restore previous packing rules
#pragma pack(pop)

// Whether the body of a PE32 section is data of MSI, with the text and the info of the section then
bool isMsiData(const UByteArray & body, UString & text, ItemInfo & info);

#endif // MSI_DATA_H
