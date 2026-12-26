/* der.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 A reader of DER, in which certificates and signatures are written.
 */

#include "der.h"

#include "bytereader.h"

bool readDerElement(const UByteArray & der, const UINT32 offset, const UINT32 end, DerElement & element)
{
    const ByteReader reader(der);
    UINT8 tag = 0;
    UINT8 first = 0;
    if (offset >= end || !reader.read(offset, tag) || !reader.read((UINT64)offset + 1, first))
        return false;
    if ((tag & DER_TAG_NUMBER_MASK) == DER_TAG_NUMBER_MASK)
        return false;
    UINT64 length = first;
    UINT64 valueOffset = (UINT64)offset + 2;
    if (first & DER_LENGTH_LONG) {
        const UINT32 count = first & (DER_LENGTH_LONG - 1);
        if (count == 0 || count > sizeof(UINT32))
            return false;
        length = 0;
        for (UINT32 i = 0; i < count; i++) {
            UINT8 byte = 0;
            if (!reader.read(valueOffset + i, byte))
                return false;
            length = (length << 8) | byte;
        }
        valueOffset += count;
    }
    if (valueOffset + length > end)
        return false;
    element.tag = tag;
    element.offset = offset;
    element.valueOffset = (UINT32)valueOffset;
    element.end = (UINT32)(valueOffset + length);
    return true;
}

DerChildren derChildrenOf(const UByteArray & der, const DerElement & parent)
{
    DerChildren children = { der, parent.valueOffset, parent.end };
    return children;
}

bool readNextDer(DerChildren & children, DerElement & child)
{
    if (!readDerElement(children.der, children.next, children.end, child))
        return false;
    children.next = child.end;
    return true;
}

bool nextDerChild(DerChildren & children, const UINT8 tag, DerElement & child)
{
    if (!readDerElement(children.der, children.next, children.end, child) || child.tag != tag)
        return false;
    children.next = child.end;
    return true;
}

UByteArray derValueOf(const UByteArray & der, const DerElement & element)
{
    return der.mid((int)element.valueOffset, (int)(element.end - element.valueOffset));
}

UByteArray derBytesOf(const UByteArray & der, const DerElement & element)
{
    return der.mid((int)element.offset, (int)(element.end - element.offset));
}

bool derAlgorithmOf(const UByteArray & der, const DerElement & algorithm, UByteArray & identifier)
{
    DerChildren children = derChildrenOf(der, algorithm);
    DerElement oid;
    if (!nextDerChild(children, DER_TAG_OID, oid))
        return false;
    identifier = derValueOf(der, oid);
    return true;
}

UByteArray derUnsignedOf(const UByteArray & value)
{
    int first = 0;
    while (first < value.size() && value[(uint32_t)first] == 0)
        first++;
    return value.mid(first);
}
