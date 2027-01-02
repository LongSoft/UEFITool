/* intel_image.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The Intel image: the regions its flash descriptor places, the paddings between them, and the parsers
 of the regions.
 */

#ifndef INTEL_IMAGE_H
#define INTEL_IMAGE_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;

// Make sure we use right packing rules
#pragma pack(push, 1)

typedef struct GBE_MAC_ADDRESS_ {
    UINT8 vendor[3];
    UINT8 device[3];
} GBE_MAC_ADDRESS;

#define GBE_VERSION_OFFSET 10

typedef struct GBE_VERSION_ {
    union {
        LittleEndianBits<UINT8, 0, 4> id;
        LittleEndianBits<UINT8, 4, 4> minor;
    };
    UINT8 major;
} GBE_VERSION;

// The firmware of newer Ethernet controllers, such as the E825-C, starts with words, of which the first says
// whether the others are valid. Three of its areas have a pair of words each: where the area lies, and the size
// of one of its two copies, which follow each other
#define ETHERNET_CONTROL_WORD_VALID 1
#define ETHERNET_AREAS              3
#define ETHERNET_COPIES             2
#define ETHERNET_AREA_UNIT          0x1000

typedef struct ETHERNET_AREA_ {
    union {
        LittleEndianBits<UINT16, 0, 15> Offset;
        LittleEndianBits<UINT16, 15, 1> OffsetInUnits; // It is in words otherwise
    };
    LE_UINT16 CopySize;
} ETHERNET_AREA;

typedef struct ETHERNET_FIRMWARE_HEADER_ {
    union {
        LE_UINT16 ControlWord;
        LittleEndianBits<UINT16, 6, 2> Validity;
    };
    UINT8 OtherWords[0x82];
    ETHERNET_AREA Areas[ETHERNET_AREAS]; // The controller's settings and code, the option ROM and the netlist
} ETHERNET_FIRMWARE_HEADER;

// Restore previous packing rules
#pragma pack(pop)

// Parses an Intel image, which starts with a flash descriptor, and adds it below parent with its regions
USTATUS parseIntelImage(ParserContext & context, const UByteArray & intelImage, const UINT32 localOffset,
                        const UModelIndex & parent, UModelIndex & index);
// Adds an ME region, of an Intel image or a file of its own, and parses its layout
USTATUS parseMeRegion(ParserContext & context, const UByteArray & me, const UINT32 localOffset,
                      const UModelIndex & parent, UModelIndex & index);

#endif // INTEL_IMAGE_H
