/* protectedranges.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 What the checks of protected ranges share. Such a range is a part of the image whose hash is stored elsewhere in
 it, by firmware that verifies itself. Boot Guard and several vendors have tables of them.
 */

#ifndef PROTECTEDRANGES_H
#define PROTECTEDRANGES_H

#include <utility>
#include <vector>

#include "basetypes.h"
#include "parsercontext.h"
#include "records.h"
#include "ubytearray.h"
#include "ustring.h"

// Ranges of image bytes by their start and end
typedef std::vector<std::pair<UINT64, UINT64>> ByteRanges;
// The same bytes in order, without ranges that meet or overlap
ByteRanges joined(ByteRanges ranges);
// The bytes of a region of the image, with FFh in place of all that the ranges leave out. Empty if the region or
// one of the ranges lies outside
UByteArray withErasedGaps(const UByteArray & image, const HASHED_REGION_RECORD & region,
                          const ByteRanges & ranges);
// Where some bytes of an item lie in the image. Those in unpacked data have no place there, and those of an item
// across the cut of split data can lie at either of its places, or at both
ByteRanges placesOf(const TreeModel* model, const UModelIndex & index, const UINT32 offset, const UINT32 size);

// Whether an entry of a table of ranges is used. The others are blank or have no size
bool isUsedRange(const UINT32 base, const UINT32 size);

// Whether the parser left out records of an item that has too many of them. They can be hashes of any bytes
bool hasDroppedRecords(const TreeModel* model, const UModelIndex & index);

// The ranges one item lists, which follow each other, from the first of them on
std::vector<PROTECTED_RANGE> rangesOfOneItem(const std::vector<PROTECTED_RANGE> & ranges, const size_t first);

// What subtracted from the address of a range gives its offset in the opened image. Each bank of an AMD image has
// a mapping of its own, and the item that lists the range can lie in decompressed data. 4 GB or more if none is
// known
UINT64 rangeAddressDiff(const ParserContext & context, const PROTECTED_RANGE & range);
// Turns the address of a range into its offset in the opened image
void placeRange(const ParserContext & context, PROTECTED_RANGE & range);

// An image can hold the BIOS or its boot block more than once, each with tables of its own that count from the end
// of their copy. A copy has only what lies closer to its end than the next copy ends behind it, and the rest is in
// the main BIOS. Moves a range that counts from the end of the flash into the copy with the item that lists it
void moveToOwnCopy(const ParserContext & context, const UINT64 flashEnd, PROTECTED_RANGE & range);
// Turns the address of a range into its offset in the opened image, in the copy with the item that lists it
void placeRangeInCopy(const ParserContext & context, PROTECTED_RANGE & range);

// Ranges come from the image itself and can lie anywhere, but only those in the opened image can be verified. Adds
// a message about one that doesn't lie there. The kind names the format
bool isRangeInImage(ParserContext & context, const UModelIndex & root, const PROTECTED_RANGE & range,
                    const char* kind);

// Whether bytes of the image can still be hashed for the item that asks for it. An image can name any number of
// ranges, so there is a limit, and one message tells when it is reached
bool mayHashRange(ParserContext & context, const UModelIndex & source, const UINT64 size);

// Joins the bytes of ranges in the image, for a number of hashes over all of them. False if that is too much
bool joinRanges(ParserContext & context, const std::vector<PROTECTED_RANGE> & ranges, const UINT32 hashes,
                UByteArray & joined);

bool hasUnknownAlgorithm(const PROTECTED_RANGE & range);

// One of IntegrityResults: what the stored hash of a range in the image is, not verified for an unknown algorithm
// or when there is too much to hash
UINT8 verifyRange(ParserContext & context, const PROTECTED_RANGE & range);

// The range with its kind and place, and what a message about a wrong hash says
UString rangeText(const char* kind, const PROTECTED_RANGE & range);
UString rangeMismatchText(const char* kind, const PROTECTED_RANGE & range);

// Records the result on the item with the hash
void keepRangeResult(ParserContext & context, const PROTECTED_RANGE & range, const UINT8 mechanism,
                     const UINT8 result);

// Records that a hash can't be verified, with the part of its range that lies in the image
void keepPartInImage(ParserContext & context, const PROTECTED_RANGE & range, const UINT8 mechanism);

// The same for a hash whose range isn't known
void keepUnplacedHash(ParserContext & context, const PROTECTED_RANGE & range, const UINT8 mechanism);

// Verifies what needs no addresses of the whole image: the range and hash tables of HP, the hashed ROM layouts of
// AMI, the root keys of PFR, and the manifests of controllers
void verifyVendorTables(ParserContext & context, const UModelIndex & index);
// Verifies all ranges the parsers found: those of the vendor tables, the IBB sets of Boot Guard, and the ranges
// that hash files, boot policies and other items list
USTATUS checkProtectedRanges(ParserContext & context, const UModelIndex & index);
// The same for an image that no volume top file maps, where only ranges that need no address can be found
void checkUnmappedProtectedRanges(ParserContext & context, const UModelIndex & index);

// Works out from all integrity records how much of each item hashes and signatures cover, and their worst result,
// where a valid signature wins over what can't be verified. A hash in signed bytes counts as signed unless the
// signature is invalid or among the untrusted ones. Goes last, when the tree is whole
void findCoveredItems(TreeModel* model, const UModelIndex & root,
                      const std::vector<std::pair<UModelIndex, UINT8>> & untrustedSignatures =
                          std::vector<std::pair<UModelIndex, UINT8>>());
// Gives covered items the result of their own hash instead of the one of all hashes over the packed data they
// share with others. Goes behind findCoveredItems
void setOwnResults(TreeModel* model, const std::vector<std::pair<UModelIndex, UINT8>> & results);
// Warns about the volumes with executables that nothing covers, if others in the image are covered, and about the
// places in covered volumes where an executable could be added. The other volumes that have such a place get one
// message for all of them. Needs the results of findCoveredItems
void reportUncoveredVolumes(ParserContext & context, const UModelIndex & root);
// Tells whether signatures protect the hashes of the volumes with executables, and warns if they don't
void reportUnsignedHashes(ParserContext & context, const UModelIndex & root);
// Warns about the volumes that hold executables next to a variable store
void reportWritableExecutables(ParserContext & context);

#endif // PROTECTEDRANGES_H
