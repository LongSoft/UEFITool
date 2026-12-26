/* der.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 A reader of DER, in which certificates and signatures are written.
 */

#ifndef DER_H
#define DER_H

#include "basetypes.h"
#include "ubytearray.h"

// The tags of the elements that signatures and certificates are made of
#define DER_TAG_INTEGER      0x02
#define DER_TAG_BIT_STRING   0x03
#define DER_TAG_OCTET_STRING 0x04
#define DER_TAG_OID          0x06
#define DER_TAG_UTF8_STRING  0x0C
#define DER_TAG_PRINTABLE    0x13 // PrintableString
#define DER_TAG_TELETEX      0x14 // TeletexString, which certificates use for plain text too
#define DER_TAG_IA5_STRING   0x16
#define DER_TAG_UTC_TIME     0x17 // With two digits of the year
#define DER_TAG_BMP_STRING   0x1E // Two bytes for each character, the high one first
#define DER_TAG_SEQUENCE     0x30
#define DER_TAG_SET          0x31
#define DER_TAG_CONTEXT_0    0xA0 // The first optional or chosen field of a structure
#define DER_TAG_CONTEXT_1    0xA1

// A tag with all of these bits set has its number in further bytes, which none of them uses
#define DER_TAG_NUMBER_MASK 0x1F
// A first length byte with this bit set gives the number of length bytes that follow
#define DER_LENGTH_LONG 0x80

// An element: its tag, and where it and its value are in the data
struct DerElement {
    UINT8 tag;
    UINT32 offset;
    UINT32 valueOffset;
    UINT32 end;
};

// The children of an element, read one after another
struct DerChildren {
    const UByteArray & der;
    UINT32 next;
    UINT32 end;
};

// Reads the element at the offset, which has to end by the end given. DER has no indefinite lengths, and lengths
// of more than 4 bytes can't fit
bool readDerElement(const UByteArray & der, const UINT32 offset, const UINT32 end, DerElement & element);
DerChildren derChildrenOf(const UByteArray & der, const DerElement & parent);
bool readNextDer(DerChildren & children, DerElement & child);
// Reads the next child if it has the tag given, so an optional field that isn't there is left for the next read
bool nextDerChild(DerChildren & children, const UINT8 tag, DerElement & child);
UByteArray derValueOf(const UByteArray & der, const DerElement & element);
UByteArray derBytesOf(const UByteArray & der, const DerElement & element);
// The identifier of an algorithm, which its parameters may follow
bool derAlgorithmOf(const UByteArray & der, const DerElement & algorithm, UByteArray & identifier);
// An integer as a number without a sign: DER puts a zero byte in front of one whose highest bit is set
UByteArray derUnsignedOf(const UByteArray & value);

#endif // DER_H
