/* me_helpers.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The pieces that test images of Intel ME regions and CSE partitions are built from.
 */

#ifndef ME_HELPERS_H
#define ME_HELPERS_H

#include <string>
#include <vector>

#include "../../common/basetypes.h"
#include "../../common/treemodel.h"

// An ME region file of 2000h bytes: the ROM bypass vector given, then a partition table of one code partition,
// FTPR at 1000h and 1000h long, with a header of the length given and a checksum making its bytes add up to 0
std::string meRegionFile(const std::string & vector, const UINT8 headerLength);

UINT8 rootSubtype(const std::string & file);

// The manifest an ME 6 or 7 code partition starts with: the header, version 6.2.50.1062, the partition name and
// 8 bytes, no module entries, then the extensions given, with the manifest's size covering them
std::string meManifest(const std::string & name, const std::string & extensions);

// An update partition's entry naming a code partition at the offset given from the entry, with the partition's
// SHA-256 stored byte-reversed
std::string udcEntry(const std::string & name, const UINT32 offset, const std::string & partition);

// An update partition's entry giving the glue partition's place from the entry, or offset and size 0 for none
std::string gltExtension(const UINT32 offset, const UINT32 size);

std::string mcpExtension(const UINT32 codeSize, const UINT32 manifestSize);

// An ME 6 update image: the update partition at 0, whose entries name FTPR at 1000h and NFTP at 2000h, and
// with glue, an 800h-byte GLUT partition at 3000h
std::string me6UpdateImage(const bool glue = false);

// A file holding one CSE partition: a version 2 CPD named TEST with one entry of 100h bytes at 40h, then FFh
std::string cpdFile(const UINT8 headerVersion, const UINT32 entries);

// A code partition of the size given, as a CPD with the header version given and a manifest only, whose extension
// of the type given holds partitionLength, after an extension of another type
std::string codePartition(const char* name, const UINT8 headerVersion, const UINT32 extensionType,
                          const UINT32 partitionLength, const size_t size);

// An ME update file whose only listed partition ends at 1F40h, with the bytes given behind it
std::string meUpdateFileWith(const std::string & unlisted);

// The name, offset and size of each item in an ME region file's root
std::vector<std::string> regionItems(const std::string & file, TreeModel & model);

// A BPDT with one entry, for a code partition of the size given at 1000h
std::string bpdtPartition(const std::string & partition);

// An Intel image whose ME region at 1000h is an IFWI 1.7 layout with the flags given. Its data partition starts
// with a partition table of two entries, FTPR at 2000h and RSTR behind the table, and has a copy of the table
// 1000h behind it when asked for
std::string ifwi17Image(const UINT8 flags, const bool copy);

std::string cseModule();

std::string unpackedCseModule();

// A hash of the size given, in the reversed byte order module metadata keeps it in
std::string reversedHash(const std::string & data, const size_t size);

// A file holding one CSE partition of a manifest, the metadata of a module and the module itself at 200h. The
// metadata holds the module attributes given, with an uncompressed size of 300h
std::string cseModuleFile(const std::string & module, const UINT8 compression, const UINT8 encryption,
                          const std::string & hash);

// Parses such a file and returns the module's item and the messages
UModelIndex parseCseModule(const std::string & file, TreeModel & model, std::vector<std::string> & messages);

// An entry of an ME 6 to 10 manifest describing a module, whose flags hold its compression in bits 4 to 6
std::string meModuleEntry(const std::string & name, const std::string & unpacked, const UINT32 offset,
                          const size_t packedSize, const UINT8 compression, const size_t entrySize);

// The code partition of meRegionFile with the modules of ME 6 to 10: two Huffman ones with their chunk table at
// 600h and data at 650h, an LZMA one at 750h and a stored one at 900h. In TXE, entries are longer, LZMA streams
// have three more zero bytes, and no module is a Huffman one
std::string meCodePartition(const bool txe);

// Parses an ME region with that partition and returns the partition's item and the messages
UModelIndex parseMeCodePartition(const std::string & partition, TreeModel & model,
                                 std::vector<std::string> & messages);

// The name, offset and size of each child of an item
std::vector<std::string> childItems(const TreeModel & model, const UModelIndex & index);

// Huffman codewords, given as digits, as bytes with the highest bit first
std::string packBits(const std::string & bits);

std::string repeated(const std::string & codeword, const size_t count);

// A Huffman module of two 1000h-byte pages, the first packed as code and the second as data, with the codes of
// ME 11 or ME 12: some symbols, among them those of the longest codewords, then zeros
std::string huffmanModule(const bool me11);

std::string unpackedHuffmanModule(const bool me11);

// A CSE partition file of the version given, holding a Huffman module with the codes of ME 11 or ME 12 that
// unpacks to the size given. Without metadata, its item runs past its data into FFh bytes
std::string cseHuffmanFile(const std::string & module, const bool me11, const UINT16 major, const UINT16 minor,
                           const bool metadata, const UINT32 size = 0x2000, const UINT8 encryption = 0);

static const UINT32 splitFirstPart = 1;

static const UINT32 splitSecondPart = 2;

// An OBB partition of 5000h bytes: volumes named IBBR at 1000h, OBB at 1800h and NvStorage at 4800h. The files of
// the second one lie at 48h, 460h and 1C78h
std::string obbPartition();

// An $IMD record of the given name, version 5.9.69.0 and value, followed by its properties
std::string imdRecord(const std::string & name, const UINT16 value, const std::string & properties = "");

std::string imdProperty(const std::string & key, const std::string & value);

// An $IMD directory of the given records with its CRC-32, at the start of region 2 of the Intel image above
std::string imdImage(const std::vector<std::string> & records);

#endif // ME_HELPERS_H
