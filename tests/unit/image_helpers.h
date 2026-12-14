/* image_helpers.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The pieces that test images are built from, such as files, volumes and flash descriptors, and searches for what
 the parser makes of them. Every test of a parser can use them.
 */

#ifndef IMAGE_HELPERS_H
#define IMAGE_HELPERS_H

#include <string>
#include <utility>
#include <vector>

#include "../../common/basetypes.h"
#include "../../common/ffsparser.h"
#include "../../common/records.h"
#include "../../common/treemodel.h"
#include "../../common/ubytearray.h"
#include "unit_tests.h"

// Writes the lowest bytes of a value, little-endian
void put(std::string & bytes, const size_t offset, const UINT64 value, const size_t size);
UByteArray toBytes(const std::string & bytes);
std::string ffsSection(const UINT8 type, const std::string & body);

// A file with the given 16 GUID bytes, a valid header checksum, no data checksum, and the state of a valid
// file for erase polarity 1
std::string ffsFileWithGuid(const std::string & guid, const UINT8 type, const std::string & body,
                            const UINT8 attributes = 0);

// A file with a GUID of 16 copies of one byte
std::string ffsFile(const UINT8 guidByte, const UINT8 type, const std::string & body, const UINT8 attributes = 0);

// An FFSv2 volume of erase polarity 1 with one block, holding the files at 8-byte steps, of the given size or
// with some free space
std::string ffsVolume(const std::vector<std::string> & files, const size_t volumeSize = 0);

// The physical address of an offset in a volume of the given size that ends at 4 GB
UINT32 topAddress(const size_t size, const size_t offset);

// A FIT: the header entry, then an entry of the given size for each (address, type)
std::string fitTable(const std::vector<std::pair<UINT64, UINT8>> & entries, const UINT32 size = 1);

// A volume of the given size meant to end at 4 GB: the files from 48h at 8-byte steps, a pad file filling the
// rest, and a volume top file of E8h body bytes at the end, holding the FIT's address 40h before its end
std::string topVolume(const std::vector<std::string> & files, const UINT32 fitAddress = 0,
                      const size_t size = 0x10000);

// A region of the descriptor below: its number, first and last 4 KB block
std::vector<UINT16> region(const UINT16 number, const UINT16 first, const UINT16 last);

// A v2 Intel descriptor of 4 KB with the given regions, as region number and first and last 4 KB block; the other
// regions are unused
std::string intelDescriptor(const std::vector<std::vector<UINT16>> & regions);

// An Intel image of the descriptor in block 0, the ME region in block 1, the BIOS region in blocks 2 and 3 with
// an empty volume, and a Reserved1 region in block 4 when asked for
std::string intelImage(const bool reserved);

// A Boot Guard v2 key signature: a 2048-bit RSA key of modulus bytes C3h and exponent 10001h, and a signature that
// doesn't verify
std::string keySignatureV2();

// A Boot Guard v2 Key Manifest with one hash, at 24h, and the key signature above behind it
std::string keyManifestV2();

// An image with the area as data in front of a volume
UByteArray imageWithControllerFirmware(const std::string & area);

// A volume with the block right behind its free space, and nothing but erased bytes behind the block
UByteArray volumeEndingWith(const std::string & block, const UINT32 blankSize);
std::string padTo(std::string data, const size_t size, const char fill);

// The bytes of a string of hex digits
std::string bytesOfHex(const char* hex);

// The modulus of a published 2048-bit RSA test key, and the two numbers of a published ECDSA P-256 one. The
// private keys are published too, so tests can have signatures made with them. Big-endian
extern const char* manifestKeyModulus;
extern const char* ecdsaTestKey;
// A PE32 image section with the given image base and characteristics, a base relocation directory of the given
// size, and some code after the headers
std::string pe32Section(const UINT32 imageBase, const UINT16 characteristics, const UINT32 relocationsSize);
// A GUIDed section of LZMA compressed data that needs processing, its data right after its 24-byte header
std::string lzmaSection(const std::string & compressed);

// LZMA data with the header EDK2 uses, decompressing to a firmware volume image section that holds an FFSv2
// volume of 1000h bytes with one raw file: GUID 51515151-5151-5151-5151-515151515151, attributes 04h (fixed),
// a body of 16 bytes of 'x'
std::string compressedFixedFile();

// Fletcher-32 over 16-bit words, the checksum of AMD directory tables
UINT32 fletcher32(const std::string & bytes);

// An AMD directory table with its entries, additional info and checksum
std::string amdDirectory(const UINT32 cookie, const std::vector<std::string> & entries,
                         const UINT32 additionalInfo = 0);

// A PSP directory entry of the type and size at the physical address
std::string pspEntry(const UINT8 type, const UINT32 size, const UINT64 address);

// HP's backup of the boot block: a marker, the size of the block and a signature in front of the content
std::string hpBootBlock(const std::string & marker, const std::string & content, const size_t size);
// The table of 1000h bytes with its signature in front
std::string dellHashTable(const std::string & records);
// A volume of the name Dell uses for its tables, without files and with the data given at the offsets given
std::string dellVolume(const std::vector<std::pair<UINT32, std::string>> & blocks);
// A legacy option ROM of two blocks whose bytes sum up to 0
std::string optionRom(const UINT8 baseClass);

// Makes the byte at the given place bring the sum of all bytes to 0
void putChecksum8(std::string & data, const size_t offset);

// Intel's video BIOS table: a header with the platform's name, and the data with the text of the build
std::string videoBiosTable();
// A JPEG picture of 300 x 200 with stuffed bytes and a restart marker in its coded data
std::string jpegPicture();
// A record of an NSDB store for a SKU and a set of defaults, padded to 8 bytes
std::string nsdbRecord(const UINT64 skuId, const UINT16 defaultId, const std::string & data);

std::string nsdbStore(const std::string & records);

// The default settings of an NSDB store: a variable store of one variable with 5 bytes of data, at 42h for "Ab"
std::string nsdbSettings(const std::string & name = "Ab");

UByteArray nsdbImage(const std::string & body);
size_t pinCount(const TreeModel & model, const UModelIndex & index, const UINT8 reason, const UINT8 detail = 0);

int countItems(const TreeModel & model, const UINT8 type, const UModelIndex & index = UModelIndex());

// The first item of a type in tree order, or an invalid index
UModelIndex firstItem(const TreeModel & model, const UINT8 type, const UModelIndex & index = UModelIndex());

UModelIndex firstOfSubtype(const TreeModel & model, const UINT8 type, const UINT8 subtype,
                           const UModelIndex & index = UModelIndex());

std::vector<UModelIndex> childrenOf(const TreeModel & model, const UModelIndex & index);

bool hasMessage(const FfsParser & parser, const std::string & text);
// Whether the data behind the files of a volume isn't known
bool unknownVolumeData(const FfsParser & parser);
size_t messageCount(const FfsParser & parser, const std::string & text);

// The level of the first message with the text, or -1 when there is none
int messageLevel(const FfsParser & parser, const std::string & text);
// Where the first message with the number stands in the list, or -1
int messagePosition(const FfsParser & parser, const UINT32 number);

std::vector<PIN_RECORD> pinsOf(const TreeModel & model, const UModelIndex & index);
size_t countPins(const TreeModel & model, const UModelIndex & index = UModelIndex());
std::vector<REFERENCE_RECORD> referencesOf(const TreeModel & model, const UModelIndex & index);
std::vector<INTEGRITY_RECORD> integrityOf(const TreeModel & model, const UModelIndex & index);
size_t countIntegrity(const TreeModel & model, const UModelIndex & index);

#endif // IMAGE_HELPERS_H
