/* utility.h

Copyright (c) 2016, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#ifndef UTILITY_H
#define UTILITY_H

#include <string>
#include <vector>

#include "../common/third-party/zlib/zlib.h"

#include "../common/third-party/brotli/include/brotli/decode.h"

#include "basetypes.h"
#include "bytereader.h"
#include "ustring.h"
#include "treemodel.h"
#include "records.h"

// Returns text representation of 4CC value
UString fourCC(const UINT32 value);

// Returns bytes as string when all bytes are ascii visible, hex representation otherwise
UString visibleAsciiOrHex(const UINT8* bytes, UINT32 length);

// The bytes of an array as a string, which the hash functions and item infos take
std::string byteString(const UByteArray & data);

// The highest values of a byte of packed BCD, and of the parts of a date and a time in one
#define BCD_LAST_BYTE   0x99
#define BCD_LAST_MONTH  0x12
#define BCD_LAST_DAY    0x31
#define BCD_LAST_HOUR   0x23
#define BCD_LAST_MINUTE 0x59

// Whether a byte holds a number of two decimal digits between the first and the last one
bool isBcd(const UINT8 value, const UINT8 first, const UINT8 last);

// Whether a date in decimal digits makes sense, in a year between the first and the last one
bool isBcdDate(const UINT8 day, const UINT8 month, const UINT16 year, const UINT16 firstYear,
               const UINT16 lastYear);

// A date as text with the year first, 2026-12-31, from plain numbers and from decimal digits. Two digits of a year
// in decimal digits are one of this century with BCD_CENTURY
#define BCD_CENTURY 0x2000
UString dateText(const UINT32 year, const UINT8 month, const UINT8 day);
UString bcdDateText(const UINT16 year, const UINT8 month, const UINT8 day);

// The same for a date in one number, 20261231h. The text is empty if that is no date of this century
UString bcdDateText(const UINT32 date);

// An EFI_TIME as text, in the ISO 8601 form
UString efiTimeToUString(const EFI_TIME & time);

// The text in a field of fixed size, up to the first byte that isn't printable, and without spaces at its end
UString fieldText(const char* field, const size_t size);

// The text in a field of fixed size that spaces or zeros fill up, up to the first zero and without spaces at its
// end. A byte that isn't printable is shown as a dot
UString paddedString(const CHAR8* chars, const UINT32 size);

// What the bytes of an erased flash read as
#define ERASED_BYTE 0xFF

// Whether that many bytes of the value stand at the offset
bool isFilledWith(const ByteReader & reader, const UINT64 offset, const UINT32 size, const UINT8 value);

// The hash of data with one of the TCG algorithms, empty for an unknown one
UByteArray hashOf(const UINT16 algorithm, const UByteArray & data);

// Bytes as hex, at most length of them, with a line break before every 32 if lines is set. A hash can
// state more bytes than it has.
UString hexBytes(const std::string & bytes, const bool lines = false, const size_t length = SIZE_MAX);

// A GUID as text, or its name in the GUID database
UString guidToUString(const EFI_GUID guid, bool convertToString = true);
bool ustringToGuid(const UString & str, EFI_GUID & guid);

// The 24-bit sizes of FFS files and sections
VOID uint32ToUint24(UINT32 size, UINT8* ffsSize);
UINT32 uint24ToUint32(const UINT8* ffsSize);

// Bytes as hex, with a space between every two digits
UString spacedHexBytes(const UByteArray & bytes);

// Big-endian numbers of 4 and 2 bytes
UINT32 bigEndian32(const UINT8* bytes);
UINT16 bigEndian16(const UINT8* bytes);

// Returns unique name for tree item
UString uniqueItemName(const UModelIndex & index);

// Makes the name usable as a file name
void fixFileName(UString & name, bool replaceSpaces);

// A text that names something from an image, for a line of its own. Names there can hold line ends, and characters
// that a terminal obeys or that nobody sees, which become question marks
UString inOneLine(const UString & text);
// The same for a text whose line feeds and tabs stay
UString inPrintableLines(const UString & text);

// Converts error code to UString
UString errorCodeToUString(USTATUS errorCode);

// The largest size data of this many compressed bytes is allowed to decompress to
UINT64 maxDecompressedSize(const UINT64 compressedSize);

// Unpacks the data of a compressed section, by the type of compression its header has.
// algorithm holds the likely one of EFI 1.1 and Tiano before the call, if it is known, and the real one after it.
// damage gets what is wrong with data that could be unpacked only in part or with errors, NULL if nothing is.
// streamSize gets the size of what was unpacked, which can be less than the data given for LZMA alone.
// isAmbiguous gets whether EFI 1.1 and Tiano both fit, and give different data
USTATUS decompress(const UByteArray & compressed, const UINT8 compressionType, UINT8 & algorithm,
                   UINT32 & dictionarySize, UByteArray & decompressed, const char** damage = NULL,
                   UINT32* streamSize = NULL, bool* isAmbiguous = NULL);

// The size that the header of such data states for what they unpack to, or 0 without one that decompress() accepts
UINT64 statedDecompressedSize(const UByteArray & compressed, const UINT8 compressionType);

// The properties EDK2's LZMA streams, and those of most other encoders, start with: lc 3, lp 0 and pb 2
#define LZMA_DEFAULT_PROPERTIES 0x5D

// Whether an LZMA stream starts at the offset whose header makes sense: the default properties, a dictionary size
// that is a power of two, and a size to unpack to that isn't 0 or more than the maximum
bool isLzmaStream(const ByteReader & reader, const UINT64 offset, const UINT64 maxUnpackedSize);

// GZIP decompression routine. After a failure, the output of this one and of those for zlib and Brotli holds what
// was unpacked before it
USTATUS gzipDecompress(const UByteArray & compressed, UByteArray & decompressed);

// ZLIB decompression routine
USTATUS zlibDecompress(const UByteArray & compressed, UByteArray & decompressed, UINT32* streamSize = NULL);

// Decompression routine for LZMA modules of CSE partitions, which have three zero bytes after the LZMA header
USTATUS cseLzmaDecompress(const UByteArray & compressed, UINT32 & dictionarySize, UByteArray & decompressed);

#define CSE_HUFFMAN_PAGE_SIZE 0x1000 // Unpacked
// Decompression routine for Huffman modules of CSE partitions, with the codes of ME 11 or those of ME 12. The
// modules don't hold the size they unpack to
USTATUS cseHuffmanDecompress(const UByteArray & compressed, const UINT32 decompressedSize, const bool me11Codes,
                             UByteArray & decompressed);

// Unpacks a chunk of a Huffman module of ME 6 to 10, which gives exactly the size asked for. Nothing in the data
// tells where they end. ME 6 has a set of codes of its own, and each set has symbols for code and for data
bool meHuffmanDecompress(const UByteArray & packed, const bool me6Codes, const bool isData, const UINT32 size,
                         UByteArray & unpacked);

// Brotli decompression routine. The memory is the sum of all blocks the unpacker asks for, not the most it has at
// a time: firmware takes them from one block of a size stated next to the stream, and gives none back
USTATUS brotliDecompress(const UByteArray & compressed, UByteArray & decompressed, UINT64* memory = NULL);

// Whether an XZ stream starts at the offset, by the magic bytes of its header
bool isXzStream(const ByteReader & reader, const UINT64 offset);

// Decompresses an XZ stream that fills the data. Streams with a check other than CRC-32 or a filter other than
// LZMA2, which no firmware known uses, fail, as do data behind the stream
USTATUS xzDecompress(const UByteArray & compressed, UByteArray & decompressed);

// 8bit sum calculation routine
UINT8 calculateSum8(const UINT8* buffer, UINT32 bufferSize);

// A copy of data with size bytes at offset zeroed, which is what a checksum that covers its own field is taken of.
// Bytes past the end of the data aren't there to zero, so then the copy is like the data
UByteArray withZeroedField(const UByteArray & data, const UINT32 offset, const UINT32 size);

// 8bit checksum calculation routine
UINT8 calculateChecksum8(const UINT8* buffer, UINT32 bufferSize);

// What makes the 16-bit words of image bytes sum to zero. The buffer holds the bytes as the image does, and each
// word is read little-endian from them, so words already read as integers mustn't be passed
UINT16 calculateChecksum16(const UINT16* buffer, UINT32 bufferSize);

// The same for 32-bit words
UINT32 calculateChecksum32(const UINT32* buffer, UINT32 bufferSize);

// Returns 0x00..0xFF if an array is filled by a single repeated value, and 0xFFFFFFFF if not
UINT32 uniformByte(const UByteArray & a, const UINT32 rcIfEmpty = UINT32_MAX);

// Returns true if an array is filled by a specified single repeated value or an array is empty
UINT32 isUniformByte(const UByteArray & a, const UINT8 value);

// Whether bytes are what an empty place in the flash holds, FFh or zeros alone
bool isEmptyPlace(const UByteArray & bytes);

// Returns padding type from its contents
UINT8 getPaddingType(const UByteArray & padding);

// Top swap exchanges the two topmost blocks below 4 GB by inverting one address bit, so the sizes of the blocks
// are powers of two. An image in one of them that is linked for the other runs in place once they are swapped
#define TOP_SWAP_MIN_SIZE 0x10000U
#define TOP_SWAP_MAX_SIZE 0x800000U
bool topSwapped(const UINT64 address, const UINT64 imageBase);

// Whether an item is the file that ends at the reset vector of a BIOS
bool isVolumeTopFile(const TreeModel* model, const UModelIndex & index);
// The volumes of the opened image that lie in no other one
std::vector<UModelIndex> outermostVolumes(const TreeModel* model);
// The last volume top file below an item, outside of compressed data
UModelIndex lastVtfBelow(const TreeModel* model, const UModelIndex & index);

// Adds a padding item, with its subtype taken from its contents
UModelIndex addPadding(TreeModel* model, const UINT32 offset, const UByteArray & padding,
                       const UModelIndex & parent);

// Adds what is behind the last entry of a store: free space when all of it is blank, a padding when it isn't, and
// nothing when the store is full
void addStoreRest(TreeModel* model, const UINT32 offset, const UByteArray & rest, const UModelIndex & store,
                  const UINT8 emptyByte = ERASED_BYTE);

// Make pattern from a hexstring with an assumption of . being any char
bool makePattern(const CHAR8* textPattern, std::vector<UINT8> & pattern, std::vector<UINT8> & patternMask);

// Find pattern in a binary blob
INTN findPattern(const UINT8* pattern, const UINT8* patternMask, UINTN patternSize, const UINT8* data,
                 UINTN dataSize, UINTN dataOff);

// Safely dereferences misaligned pointers into an image, where an integer is little-endian
template <typename T> inline T readUnaligned(const T* v, const std::true_type &)
{
    return littleEndianValue<T>(reinterpret_cast<const UINT8*>(v));
}
template <typename T> inline T readUnaligned(const T* v, const std::false_type &)
{
    T tmp = { };
    memcpy(reinterpret_cast<void*>(&tmp), reinterpret_cast<const void*>(v), sizeof(T));
    return tmp;
}
template <typename T> inline T readUnaligned(const T* v)
{
    return readUnaligned(v, std::is_integral<T>());
}

// Fletcher checksum calculation routine. A last byte alone counts as a word with a zero behind it
UINT32 fletcher32(const UByteArray & img);

// A public key as Intel stores it, with the modulus or the coordinates little-endian, as the PEM text of its
// SubjectPublicKeyInfo. An ECC key is on P-256, P-384 or SM2; a key of another size gives an empty array
UByteArray rsaPublicKeyPem(const std::string & modulus, const UINT32 exponent);
// The same for an RSA-2048 key as UEFI's certificates store it: the modulus big-endian, the exponent 65537
UByteArray rsa2048PublicKeyPem(const UINT8* modulus);
UByteArray eccPublicKeyPem(const std::string & qx, const std::string & qy, const bool sm2);

#endif // UTILITY_H
