/* builderfields.h

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#ifndef BUILDERFIELDS_H
#define BUILDERFIELDS_H

#include <vector>

#include "basetypes.h"
#include "ubytearray.h"

// A field of an item whose value follows from the item's other bytes, such as a size or a checksum
struct DerivedField {
    const char* name;
    UINT32 offset;    // In the bytes of the item
    UINT8 width;      // In bytes
    UINT8 digits;     // To show at least
    bool isBigEndian; // As those of a CBFS are
    UINT64 value;
};

// What the fields of an item are calculated from, apart from its bytes
struct FieldFacts {
    UINT32 headerSize;
    UINT32 tailSize;
    UINT8 ffsVersion;
    UINT8 volumeRevision;
    bool hasAppleCrc32;    // In the zero vector
    bool hasUsedSpace;     // In the zero vector too
    UINT32 usedSpace;      // Where the free space of the volume begins
    bool hasOtherSize;     // Than the item in the tree, so fields that nothing else corrects follow it
    UINT32 unpackedSize;   // Of the data of a compressed section or CBFS file
    UINT64 unpackerMemory; // That a Brotli section has to state now, 0 when what it states is enough
};

// Reads the sizes of the header and the tail from the bytes of a file or section, as a new item can have others
// than the one in the tree
void readFileSizes(const UByteArray & file, FieldFacts & facts);
void readSectionSizes(const UByteArray & section, FieldFacts & facts);
void readCbfsFileSizes(const UByteArray & file, FieldFacts & facts);

// Where the sections begin that a section holds as they are, 0 if it holds none or packs them. Firmware never
// looks into disposable sections, so these count as others without any
static const int MAX_NESTED_SECTIONS = 64; // As many levels as the parser goes down at most
UINT32 innerSectionsOf(const UByteArray & section, const FieldFacts & facts);

// Whether a volume has something in the place of its CRC32. Other data can lie there too
bool statesAppleCrc32(const UByteArray & volume);

// Whether a file states a size that is too small in one of the ways known of vendors, which then stays as it is
bool statesTooLittle(const UByteArray & file);

// Whether a section or file needs the longer header, which only version 3 of the file system has. The size is the
// one with the short header
bool needsLongSectionHeader(const UINT64 shortSize);
bool needsLongFileHeader(const UINT64 shortSize);

// The same item with the longer header or the short one, and its size in that. Its data stays as it is, and its
// checksums are left to the fields. Data without a whole header comes back as it is
UByteArray withSectionHeader(const UByteArray & section, const bool isLong);
UByteArray withFileHeader(const UByteArray & file, const bool isLong);

// Calculates one field over the item as it is. Returns false for an item that doesn't have the field.
// The parser has code of its own for the same fields, so that the one can be checked against the other
typedef bool (*FieldCalculator)(const UByteArray & item, const FieldFacts & facts, DerivedField & field);

// The fields of an item in the order to write them in, as a later one can cover the ones in front of it
std::vector<FieldCalculator> sectionFields();
std::vector<FieldCalculator> fileFields();
std::vector<FieldCalculator> phoenixFileFields(); // Of older Phoenix firmware, whose files have another header
std::vector<FieldCalculator> volumeFields();
std::vector<FieldCalculator> fitFields();
std::vector<FieldCalculator> compressedBiosFields(); // Of AMD's BIOS binary, which the PSP unpacks
std::vector<FieldCalculator> cbfsFileFields();       // Of a file in coreboot's file system
std::vector<FieldCalculator> acpiTableFields();      // Of a table that fills the bytes
std::vector<FieldCalculator> videoBiosTableFields(); // Of a table that the bytes begin with

// Whether the header of an ACPI table with a new body got another length. One that was wrong before stays
bool writeTableLength(const UByteArray & oldHeader, const UINT32 oldSize, UByteArray & table);

// The value the item has in the place of the field, and the calculated one put there
UINT64 storedValue(const UByteArray & item, const DerivedField & field);
void writeField(UByteArray & item, const DerivedField & field);

#endif // BUILDERFIELDS_H
