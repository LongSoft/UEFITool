/* utility.cpp

 Copyright (c) 2016, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 */

#include <algorithm>
#include <cstdio>
#include <cctype>
#include <cstring>

#include "treemodel.h"
#include "bytereader.h"
#include "utility.h"
#include "databases.h"
#include "crypto/sha1.h"
#include "crypto/sha2.h"
#include "crypto/sm3.h"
#include "compression/intel_split_code.h"
#include "compression/tiano.h"
#include "third-party/LZMA/LzmaDecompress.h"
#include "third-party/csehuffman/csehuffmantables.h"
#include "third-party/mehuffman/mehuffmantables.h"
#include "third-party/xz/xz.h"
#include "formats/uefi/uefi_file.h"
#include "formats/uefi/uefi_section.h"

// Returns bytes as string when all bytes are ascii visible, hex representation otherwise
UString visibleAsciiOrHex(const UINT8* bytes, UINT32 length)
{
    bool ascii = true;
    UString asciiString;
    UString hexString;

    for (UINT32 i = 0; i < length; i++) {
        hexString += usprintf("%02X", bytes[i]);

        if (ascii
            && i > 0
            && bytes[i]
                == '\x00') { // Check for the rest of the buffer being zeroes, and make the whole previous string visible, if so
            for (UINT32 j = i + 1; j < length; j++) {
                if (bytes[j] != '\x00') {
                    ascii = false;
                    break;
                }
            }

            if (ascii) {
                // No need to continue iterating over every symbol, we did it already
                break;
            }
        }
        else if (bytes[i] < '\x20' || bytes[i] > '\x7E') { // Explicit ascii codes to avoid locale dependency
            ascii = false;
        }

        if (ascii) {
            asciiString += usprintf("%c", bytes[i]);
        }
    }

    if (ascii) {
        return asciiString;
    }

    return hexString;
}

bool isBcd(const UINT8 value, const UINT8 first, const UINT8 last)
{
    const UINT8 lastDigit = 9;
    return value % 0x10 <= lastDigit && value >= first && value <= last;
}

bool isBcdDate(const UINT8 day, const UINT8 month, const UINT16 year, const UINT16 firstYear,
               const UINT16 lastYear)
{
    const UINT8 lastDay = 0x31;
    const UINT8 lastMonth = 0x12;
    const UINT8 lastNumber = 0x99;
    if (year < firstYear || year > lastYear)
        return false;
    return isBcd(day, 1, lastDay)
        && isBcd(month, 1, lastMonth)
        && isBcd((UINT8)(year >> 8), 0, lastNumber)
        && isBcd((UINT8)year, 0, lastNumber);
}

UString dateText(const UINT32 year, const UINT8 month, const UINT8 day)
{
    return usprintf("%04u-%02u-%02u", year, month, day);
}

UString bcdDateText(const UINT16 year, const UINT8 month, const UINT8 day)
{
    return usprintf("%04X-%02X-%02X", year, month, day);
}

UString bcdDateText(const UINT32 date)
{
    const UINT16 year = (UINT16)(date >> 16);
    const UINT8 month = (UINT8)(date >> 8);
    const UINT8 day = (UINT8)date;
    if (!isBcdDate(day, month, year, BCD_CENTURY, BCD_CENTURY | BCD_LAST_BYTE))
        return UString();
    return bcdDateText(year, month, day);
}

UString paddedString(const CHAR8* chars, const UINT32 size)
{
    std::string text;
    for (UINT32 i = 0; i < size && chars[i] != 0; i++) {
        const bool isPrintable = chars[i] >= ' ' && chars[i] <= '~';
        text += isPrintable ? chars[i] : '.';
    }
    text.erase(text.find_last_not_of(' ') + 1);
    return UString(text.c_str());
}

UString efiTimeToUString(const EFI_TIME & time)
{
    return dateText(time.Year, time.Month, time.Day)
        + usprintf("T%02u:%02u:%02u.%u", time.Hour, time.Minute, time.Second, time.Nanosecond);
}

UString fieldText(const char* field, const size_t size)
{
    std::string text;
    for (size_t i = 0; i < size && field[i] >= ' ' && field[i] <= '~'; i++)
        text += field[i];
    return UString(text.substr(0, text.find_last_not_of(' ') + 1).c_str());
}

UByteArray hashOf(const UINT16 algorithm, const UByteArray & data)
{
    UINT8 hash[SHA512_HASH_SIZE] = { };
    int size = 0;
    switch (algorithm) {
        case TCG_HASH_ALGORITHM_ID_SHA1:
            sha1(data.constData(), data.size(), hash);
            size = SHA1_HASH_SIZE;
            break;
        case TCG_HASH_ALGORITHM_ID_SHA256:
            sha256(data.constData(), data.size(), hash);
            size = SHA256_HASH_SIZE;
            break;
        case TCG_HASH_ALGORITHM_ID_SHA384:
            sha384(data.constData(), data.size(), hash);
            size = SHA384_HASH_SIZE;
            break;
        case TCG_HASH_ALGORITHM_ID_SHA512:
            sha512(data.constData(), data.size(), hash);
            size = SHA512_HASH_SIZE;
            break;
        case TCG_HASH_ALGORITHM_ID_SM3:
            sm3(data.constData(), data.size(), hash);
            size = SM3_HASH_SIZE;
            break;
    }
    return UByteArray(reinterpret_cast<const char*>(hash), size);
}

bool isFilledWith(const ByteReader & reader, const UINT64 offset, const UINT32 size, const UINT8 value)
{
    if (!reader.fits(offset, size))
        return false;
    // Most ranges asked about aren't filled, and their first bytes tell
    const UINT32 pieceSize = 0x400;
    std::vector<UINT8> bytes;
    for (UINT32 done = 0; done < size; done += (UINT32)bytes.size()) {
        if (!reader.readArray(offset + done, std::min(pieceSize, size - done), bytes)
            || std::count(bytes.begin(), bytes.end(), value) != (std::ptrdiff_t)bytes.size())
            return false;
    }
    return true;
}

std::string byteString(const UByteArray & data)
{
    return std::string(data.constData(), (size_t)data.size());
}

UString hexBytes(const std::string & bytes, const bool lines, const size_t length)
{
    UString result;
    for (size_t i = 0; i < length && i < bytes.size(); i++) {
        if (lines && i % 32 == 0)
            result += UString("\n");
        result += usprintf("%02X", (UINT8)bytes[i]);
    }
    return result;
}

UString spacedHexBytes(const UByteArray & bytes)
{
    UString result;
    for (int i = 0; i < bytes.size(); i++) {
        if (i > 0)
            result += UString(" ");
        result += usprintf("%02X", (UINT8)bytes.at(i));
    }
    return result;
}

UINT32 bigEndian32(const UINT8* bytes)
{
    UINT32 value = 0;
    for (size_t i = 0; i < sizeof(value); i++)
        value = value << 8 | bytes[i];
    return value;
}

UINT16 bigEndian16(const UINT8* bytes)
{
    return (UINT16)((UINT32)bytes[0] << 8 | bytes[1]);
}

// Returns unique name string based for tree item
UString uniqueItemName(const UModelIndex & index)
{
    // Sanity check
    if (!index.isValid())
        return UString("InvalidIndex");

    // Get model from index
    const TreeModel* model = static_cast<const TreeModel*>(index.model());

    // Construct the name
    UString itemName = model->name(index);
    UString itemText = model->text(index);

    // Default name
    UString name = itemName;
    switch (model->type(index)) {
        case Types::NvarEntry:
        case Types::VssEntry:
        case Types::SysFEntry:
        case Types::EvsaEntry:
        case Types::Var2Entry:
        case Types::PhoenixFlashMapEntry:
        case Types::InsydeFlashDeviceMapEntry:
        case Types::AcpiTable:
        case Types::PhoenixCmosVariable:
        case Types::CorebootFlashMapArea:
        case Types::CbfsFile:
        case Types::CorebootArchiveFile:
        case Types::File:    name = itemText.isEmpty() ? itemName : itemName + '_' + itemText; break;
        case Types::Section: {
            // Get parent file name
            UModelIndex fileIndex = model->findParentOfType(index, Types::File);
            UString fileText = model->text(fileIndex);
            name = fileText.isEmpty() ? model->name(fileIndex) : model->name(fileIndex) + '_' + fileText;

            // Special case of GUIDed sections
            if (model->subtype(index) == EFI_SECTION_GUID_DEFINED
                || model->subtype(index) == EFI_SECTION_FREEFORM_SUBTYPE_GUID) {
                name = model->name(index) + '_' + name;
            }
        } break;
        case Types::ExecutableImage: {
            // An image found in a file takes the file's name, as sections do
            const UModelIndex fileIndex = model->findParentOfType(index, Types::File);
            if (fileIndex.isValid()) {
                const UString fileText = model->text(fileIndex);
                name = fileText.isEmpty() ? model->name(fileIndex) : model->name(fileIndex) + '_' + fileText;
            }
        } break;
    }

    // Populate subtypeString
    UString subtypeString = itemSubtypeToUString(model->type(index), model->subtype(index));

    // Create final name
    name = itemTypeToUString(model->type(index))
        + (subtypeString.length() ? ('_' + subtypeString) : UString())
        + '_'
        + name;

    fixFileName(name, true);

    return name;
}

static const int MAX_FILE_NAME_LENGTH = 180; // Real images need about 130

// Makes the name usable as a file name
void fixFileName(UString & name, bool replaceSpaces)
{
    // Replace some symbols with underscores for compatibility
    const char table[] = {
        '/',                                      // Banned in *nix and Windows
        '<', '>', ':', '\"', '\\', '|', '?', '*', // Banned in Windows
    };
    // A name out of an image can have any length, but file systems take about 250 characters, and callers add some
    if (name.length() > MAX_FILE_NAME_LENGTH)
        name = name.left(MAX_FILE_NAME_LENGTH);
    int nameLength = (int)name.length(); // Note: Qt uses int for whatever reason.
    for (int i = 0; i < nameLength; i++) {
        if (name[i] < (char)0x20
            || // ASCII control characters, banned in Windows, hard to work with in *nix
            name[i] > '~'
            ||                                // DEL and high ASCII characters
            (replaceSpaces && name[i] == ' ') // Provides better readability
        ) {
            name[i] = '_';
            continue;
        }
        for (size_t j = 0; j < sizeof(table); j++) {
            if (name[i] == table[j]) {
                name[i] = '_';
                break;
            }
        }
    }
    if (!nameLength) {
        name = "_";
        return;
    }
    // Windows makes a folder without the spaces and periods at the end of its name, but looks for files in one
    // with them
    if (name[nameLength - 1] == ' ' || name[nameLength - 1] == '.')
        name[nameLength - 1] = '_';
}

UString inOneLine(const UString & text)
{
    static const UINT8 DELETE_CHARACTER = 0x7F;
    // In UTF-8, C2h with one of 80h to 9Fh behind it is a control character too
    static const UINT8 SECOND_SET = 0xC2;
    static const UINT8 SECOND_SET_LAST = 0x9F;
    const std::string bytes = uToUtf8(text);
    std::string line;
    for (size_t i = 0; i < bytes.size(); i++) {
        const UINT8 byte = (UINT8)bytes[i];
        const UINT8 next = i + 1 < bytes.size() ? (UINT8)bytes[i + 1] : 0;
        const bool isInSecondSet = byte == SECOND_SET && next >= 0x80 && next <= SECOND_SET_LAST;
        if (isInSecondSet)
            i++;
        const bool isControl = byte < ' ' || byte == DELETE_CHARACTER || isInSecondSet;
        line += isControl ? '?' : bytes[i];
    }
    return uFromUtf8(line);
}

// Returns text representation of error code
UString errorCodeToUString(USTATUS errorCode)
{
    switch (errorCode) {
        case U_SUCCESS:                         return UString("Success");
        case U_NOT_IMPLEMENTED:                 return UString("Not implemented");
        case U_INVALID_PARAMETER:               return UString("Function called with invalid parameter");
        case U_BUFFER_TOO_SMALL:                return UString("Buffer too small");
        case U_OUT_OF_RESOURCES:                return UString("Out of resources");
        case U_OUT_OF_MEMORY:                   return UString("Out of memory");
        case U_FILE_OPEN:                       return UString("File can't be opened");
        case U_FILE_WRITE:                      return UString("File can't be written");
        case U_ITEM_NOT_FOUND:                  return UString("Item not found");
        case U_UNKNOWN_ITEM_TYPE:               return UString("Unknown item type");
        case U_INVALID_FLASH_DESCRIPTOR:        return UString("Invalid flash descriptor");
        case U_INVALID_REGION:                  return UString("Invalid region");
        case U_EMPTY_REGION:                    return UString("Empty region");
        case U_VOLUMES_NOT_FOUND:               return UString("UEFI volumes not found");
        case U_INVALID_VOLUME:                  return UString("Invalid UEFI volume");
        case U_INVALID_FILE:                    return UString("Invalid file");
        case U_INVALID_SECTION:                 return UString("Invalid section");
        case U_STANDARD_DECOMPRESSION_FAILED:   return UString("Standard decompression failed");
        case U_CUSTOMIZED_DECOMPRESSION_FAILED: return UString("Customized decompression failed");
        case U_UNKNOWN_COMPRESSION_TYPE:        return UString("Unknown compression type");
        case U_UNKNOWN_EXTRACT_MODE:            return UString("Unknown extract mode");
        case U_DIR_ALREADY_EXIST:               return UString("Directory already exists");
        case U_DIR_CREATE:                      return UString("Directory can't be created");
        case U_DEPEX_PARSE_FAILED:              return UString("Dependency expression parsing failed");
        case U_INVALID_CAPSULE:                 return UString("Invalid capsule");
        case U_STORES_NOT_FOUND:                return UString("No known firmware found");
        case U_INVALID_STORE:                   return UString("Invalid store");
        case U_INVALID_IMAGE:                   return UString("Invalid image");
        case U_INVALID_RAW_AREA:                return UString("Invalid raw area");
        case U_INVALID_FIT:                     return UString("Invalid FIT");
        case U_INVALID_MICROCODE:               return UString("Invalid microcode");
        case U_INVALID_ACM:                     return UString("Invalid ACM");
        case U_INVALID_BOOT_GUARD_KEY_MANIFEST: return UString("Invalid Boot Guard key manifest");
        case U_INVALID_BOOT_GUARD_BOOT_POLICY:  return UString("Invalid Boot Guard boot policy");
        case U_ELEMENTS_NOT_FOUND:              return UString("Elements not found");
        case U_GZIP_DECOMPRESSION_FAILED:       return UString("GZip decompression failed");
        case U_ZLIB_DECOMPRESSION_FAILED:       return UString("Zlib decompression failed");
        case U_BROTLI_DECOMPRESSION_FAILED:     return UString("Brotli decompression failed");
        case U_HUFFMAN_DECOMPRESSION_FAILED:    return UString("Huffman decompression failed");
        case U_XZ_DECOMPRESSION_FAILED:         return UString("XZ decompression failed");
        case U_INVALID_ME_PARTITION_TABLE:      return UString("Invalid ME partition table");
        default:                                return usprintf("Unknown error %Xh", (UINT32)errorCode);
    }
}

// Malformed input can claim gigabytes of decompressed data and take minutes to parse, so decompressed data is
// limited to the larger of 128 MB and 256 times its compressed size, well above what real images need
UINT64 maxDecompressedSize(const UINT64 compressedSize)
{
    const UINT64 floor = 128ULL << 20;
    return compressedSize * 256 > floor ? compressedSize * 256 : floor;
}

UINT64 statedDecompressedSize(const UByteArray & compressed, const UINT8 compressionType)
{
    const ByteReader reader(compressed);
    const bool isLzma =
        compressionType == EFI_CUSTOMIZED_COMPRESSION || compressionType == EFI_CUSTOMIZED_COMPRESSION_LZMAF86;
    UINT32 size = 0;
    if (compressionType == EFI_STANDARD_COMPRESSION) {
        TIANO_STREAM_HEADER header;
        if (reader.read(0, header))
            size = header.UnpackedSize;
    }
    else if (isLzma && reader.fits(0, 2 * sizeof(UINT32))) {
        // In front of Intel's legacy LZMA data is a copy of the header of the first section inside
        const UINT8* data = reinterpret_cast<const UINT8*>(compressed.constData());
        const UINT32 dataSize = (UINT32)compressed.size();
        const UINT32 legacyOffset = sizeof(UINT32);
        if (LzmaGetInfo(data, dataSize, &size) != U_SUCCESS
            && LzmaGetInfo(data + legacyOffset, dataSize - legacyOffset, &size) != U_SUCCESS)
            return 0;
    }
    return size <= maxDecompressedSize((UINT64)compressed.size()) ? size : 0;
}

// Compression routines
USTATUS decompress(const UByteArray & compressedData, const UINT8 compressionType, UINT8 & algorithm,
                   UINT32 & dictionarySize, UByteArray & decompressedData, const char** damage)
{
    const UINT8* data;
    UINT32 dataSize;
    UINT8* decompressed;
    UINT32 decompressedSize = 0;

    if (compressedData.size() < 4) {
        return U_BUFFER_TOO_SMALL;
    }

    // For all but LZMA dictionary size is 0
    dictionarySize = 0;
    if (damage)
        *damage = NULL;

    switch (compressionType) {
        case EFI_NOT_COMPRESSED: {
            decompressedData = compressedData;
            algorithm = COMPRESSION_ALGORITHM_NONE;
            return U_SUCCESS;
        }
        case EFI_STANDARD_COMPRESSION: {
            const UINT8 likelyAlgorithm = algorithm;
            algorithm = COMPRESSION_ALGORITHM_UNKNOWN;
            dataSize = (UINT32)compressedData.size();
            TIANO_STREAM_HEADER header;
            if (!ByteReader(compressedData).read(0, header)
                || (UINT64)header.PackedSize + sizeof(header) != dataSize
                || header.UnpackedSize > INT32_MAX / 4
                || header.UnpackedSize > maxDecompressedSize(dataSize))
                return U_STANDARD_DECOMPRESSION_FAILED;

            TianoData unpacked;
            if (!tianoDecompress(compressedData, unpacked, likelyAlgorithm))
                return U_STANDARD_DECOMPRESSION_FAILED;
            algorithm = unpacked.algorithm;
            decompressedData = unpacked.data;
            if (damage)
                *damage = unpacked.damage;
            return U_SUCCESS;
        }
        case EFI_CUSTOMIZED_COMPRESSION: {
            // Set default algorithm to unknown
            algorithm = COMPRESSION_ALGORITHM_UNKNOWN;

            // Get buffer sizes
            data = reinterpret_cast<const UINT8*>(compressedData.constData());
            dataSize = (UINT32)compressedData.size();

            // Get info as normal LZMA section
            if (U_SUCCESS != LzmaGetInfo(data, dataSize, &decompressedSize)) {
                // Get info as Intel legacy LZMA section. In front of its LZMA header is a copy of the header of
                // the first section inside
                data += sizeof(UINT32);
                dataSize -= sizeof(UINT32);
                if (U_SUCCESS != LzmaGetInfo(data, dataSize, &decompressedSize)) {
                    return U_CUSTOMIZED_DECOMPRESSION_FAILED;
                }
                else {
                    algorithm = COMPRESSION_ALGORITHM_LZMA_INTEL_LEGACY;
                }
            }
            else {
                algorithm = COMPRESSION_ALGORITHM_LZMA;
            }
            if (decompressedSize > maxDecompressedSize(dataSize))
                return U_CUSTOMIZED_DECOMPRESSION_FAILED;

            // Allocate memory
            decompressed = static_cast<UINT8*>(malloc(decompressedSize));
            if (!decompressed) {
                return U_OUT_OF_MEMORY;
            }

            // Decompress section data
            if (U_SUCCESS != LzmaDecompress(data, dataSize, decompressed)) {
                free(decompressed);
                return U_CUSTOMIZED_DECOMPRESSION_FAILED;
            }

            if (decompressedSize > INT32_MAX) {
                free(decompressed);
                return U_CUSTOMIZED_DECOMPRESSION_FAILED;
            }

            // LZMA dictionary size is stored in bytes 1-4 of LZMA properties header
            dictionarySize = readUnaligned(reinterpret_cast<const UINT32*>(data + 1));
            decompressedData = UByteArray(reinterpret_cast<const char*>(decompressed), (int)decompressedSize);
            free(decompressed);
            if (algorithm == COMPRESSION_ALGORITHM_LZMA_INTEL_LEGACY
                && joinSplitCode(decompressedData, decompressedData))
                algorithm = COMPRESSION_ALGORITHM_LZMA_SPLIT_CODE;
            return U_SUCCESS;
        }
        case EFI_CUSTOMIZED_COMPRESSION_LZMAF86: {
            // Set default algorithm to unknown
            algorithm = COMPRESSION_ALGORITHM_UNKNOWN;

            // Get buffer sizes
            data = reinterpret_cast<const UINT8*>(compressedData.constData());
            dataSize = (UINT32)compressedData.size();

            // Get info as normal LZMA section
            if (U_SUCCESS != LzmaGetInfo(data, dataSize, &decompressedSize)) {
                return U_CUSTOMIZED_DECOMPRESSION_FAILED;
            }
            algorithm = COMPRESSION_ALGORITHM_LZMAF86;
            if (decompressedSize > maxDecompressedSize(dataSize))
                return U_CUSTOMIZED_DECOMPRESSION_FAILED;

            // Allocate memory
            decompressed = static_cast<UINT8*>(malloc(decompressedSize));
            if (!decompressed) {
                return U_OUT_OF_MEMORY;
            }

            // Decompress section data
            if (U_SUCCESS != LzmaDecompress(data, dataSize, decompressed)) {
                free(decompressed);
                return U_CUSTOMIZED_DECOMPRESSION_FAILED;
            }

            if (decompressedSize > INT32_MAX) {
                free(decompressed);
                return U_CUSTOMIZED_DECOMPRESSION_FAILED;
            }

            // The x86 branch filter is part of what this GUID names, whatever the image's architecture: images
            // for other architectures use the plain LZMA GUID. The conversion undoes the filter after decoding
            UINT32 state = 0;
            z7_BranchConvSt_X86_Dec(decompressed, decompressedSize, 0, &state);

            // LZMA dictionary size is stored in bytes 1-4 of LZMA properties header
            dictionarySize = readUnaligned(reinterpret_cast<const UINT32*>(data + 1));
            decompressedData = UByteArray(reinterpret_cast<const char*>(decompressed), (int)decompressedSize);
            free(decompressed);
            return U_SUCCESS;
        }
        default: {
            algorithm = COMPRESSION_ALGORITHM_UNKNOWN;
            return U_UNKNOWN_COMPRESSION_TYPE;
        }
    }
}

// 8bit sum calculation routine
UINT8 calculateSum8(const UINT8* buffer, UINT32 bufferSize)
{
    if (!buffer)
        return 0;

    UINT8 counter = 0;

    while (bufferSize--)
        counter += buffer[bufferSize];

    return counter;
}

UByteArray withZeroedField(const UByteArray & data, const UINT32 offset, const UINT32 size)
{
    UByteArray zeroed = data;
    if (size != 0 && (UINT64)offset + size <= (UINT64)data.size())
        memset(zeroed.data() + offset, 0, size);
    return zeroed;
}

// 8bit checksum calculation routine
UINT8 calculateChecksum8(const UINT8* buffer, UINT32 bufferSize)
{
    if (!buffer)
        return 0;

    return (UINT8)(0x100U - calculateSum8(buffer, bufferSize));
}

// 16bit checksum calculation routine
UINT16 calculateChecksum16(const UINT16* buffer, UINT32 bufferSize)
{
    if (!buffer)
        return 0;

    UINT16 counter = 0;
    UINT32 index = 0;

    bufferSize /= sizeof(UINT16);

    for (; index < bufferSize; index++) {
        counter = (UINT16)(counter + readUnaligned(buffer + index));
    }

    return (UINT16)(0x10000 - counter);
}

// 32bit checksum calculation routine
UINT32 calculateChecksum32(const UINT32* buffer, UINT32 bufferSize)
{
    if (!buffer)
        return 0;

    UINT32 counter = 0;
    UINT32 index = 0;

    bufferSize /= sizeof(UINT32);

    for (; index < bufferSize; index++) {
        counter = (UINT32)(counter + readUnaligned(buffer + index));
    }

    return (UINT32)(0x100000000ULL - counter);
}

// Returns 0x00..0xFF if an array is filled by a single repeated value, and 0xFFFFFFFF if not
UINT32 uniformByte(const UByteArray & a, const UINT32 rcIfEmpty)
{
    if (a.isEmpty())
        return rcIfEmpty;
    size_t s = a.size();
    if ((s == 1) || (s > 1 && memcmp(a.constData(), a.constData() + 1, s - 1) == 0))
        return (UINT8)a.at(0);
    return UINT32_MAX;
}

// Returns true if an array is filled by a specified single repeated value or an array is empty
UINT32 isUniformByte(const UByteArray & a, const UINT8 value)
{
    return uniformByte(a, value) == value;
}

bool isEmptyPlace(const UByteArray & bytes)
{
    const UINT32 byte = uniformByte(bytes, ERASED_BYTE);
    return byte == ERASED_BYTE || byte == (UINT8)~ERASED_BYTE;
}

// Get padding type for a given padding
UINT8 getPaddingType(const UByteArray & padding)
{
    switch (uniformByte(padding)) {
        case 0:    return Subtypes::ZeroPadding;
        case 0xFF: return Subtypes::OnePadding;
    }
    return Subtypes::DataPadding;
}

bool topSwapped(const UINT64 address, const UINT64 imageBase)
{
    const UINT64 limit = 0x100000000ULL;
    const UINT64 blockSize = address ^ imageBase;
    const bool isBlockSize =
        blockSize >= TOP_SWAP_MIN_SIZE && blockSize <= TOP_SWAP_MAX_SIZE && (blockSize & (blockSize - 1)) == 0;
    if (!isBlockSize || address >= limit || imageBase >= limit)
        return false;
    return address >= limit - 2 * blockSize && imageBase >= limit - 2 * blockSize;
}

bool isVolumeTopFile(const TreeModel* model, const UModelIndex & index)
{
    return model->type(index) == Types::File
        && model->header(index).left(sizeof(EFI_GUID)) == EFI_FFS_VOLUME_TOP_FILE_GUID;
}

static void addVolumesBelow(const TreeModel* model, const UModelIndex & index, std::vector<UModelIndex> & volumes)
{
    for (int row = 0; row < model->rowCount(index); row++) {
        const UModelIndex child = model->index(row, 0, index);
        if (!model->inImage(child))
            continue;
        if (model->type(child) == Types::Volume)
            volumes.push_back(child);
        else
            addVolumesBelow(model, child, volumes);
    }
}

std::vector<UModelIndex> outermostVolumes(const TreeModel* model)
{
    std::vector<UModelIndex> volumes;
    addVolumesBelow(model, UModelIndex(), volumes);
    return volumes;
}

UModelIndex lastVtfBelow(const TreeModel* model, const UModelIndex & index)
{
    UModelIndex last;
    for (int row = 0; row < model->rowCount(index); row++) {
        const UModelIndex child = model->index(row, 0, index);
        if (model->compressed(child))
            continue;
        const UModelIndex vtf = isVolumeTopFile(model, child) ? child : lastVtfBelow(model, child);
        if (vtf.isValid()
            && (!last.isValid()
                || (UINT64)model->base(vtf) + model->fullSize(vtf)
                    > (UINT64)model->base(last) + model->fullSize(last)))
            last = vtf;
    }
    return last;
}

UModelIndex addPadding(TreeModel* model, const UINT32 offset, const UByteArray & padding,
                       const UModelIndex & parent)
{
    return model->addItem(offset, Types::Padding, getPaddingType(padding), UString("Padding"), UString(),
                          UString(), UByteArray(), padding, UByteArray(), parent);
}

void addStoreRest(TreeModel* model, const UINT32 offset, const UByteArray & rest, const UModelIndex & store,
                  const UINT8 emptyByte)
{
    if (rest.isEmpty())
        return;
    if (!isUniformByte(rest, emptyByte)) {
        addPadding(model, offset, rest, store);
        return;
    }
    model->addItem(offset, Types::FreeSpace, 0, UString("Free space"), UString(), UString(), UByteArray(), rest,
                   UByteArray(), store);
}

static inline int char2hex(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    if (c == '.')
        return -2;
    return -1;
}

INTN findPattern(const UINT8* pattern, const UINT8* patternMask, UINTN patternSize, const UINT8* data,
                 UINTN dataSize, UINTN dataOff)
{
    if (patternSize == 0 || dataSize == 0 || dataOff >= dataSize || dataSize - dataOff < patternSize)
        return -1;

    while (dataOff + patternSize <= dataSize) {
        bool matches = true;
        for (UINTN i = 0; i < patternSize; i++) {
            if ((data[dataOff + i] & patternMask[i]) != pattern[i]) {
                matches = false;
                break;
            }
        }

        if (matches)
            return static_cast<INTN>(dataOff);

        dataOff++;
    }

    return -1;
}

bool makePattern(const CHAR8* textPattern, std::vector<UINT8> & pattern, std::vector<UINT8> & patternMask)
{
    UINTN len = std::strlen(textPattern);

    if (len == 0 || len % 2 != 0)
        return false;

    len /= 2;

    pattern.resize(len);
    patternMask.resize(len);

    for (UINTN i = 0; i < len; i++) {
        int v1 = char2hex(std::toupper(textPattern[i * 2]));
        int v2 = char2hex(std::toupper(textPattern[i * 2 + 1]));

        if (v1 == -1 || v2 == -1)
            return false;

        if (v1 != -2) {
            patternMask[i] = 0xF0;
            pattern[i] = static_cast<UINT8>(v1) << 4;
        }

        if (v2 != -2) {
            patternMask[i] |= 0x0F;
            pattern[i] |= static_cast<UINT8>(v2);
        }
    }

    return true;
}

bool isLzmaStream(const ByteReader & reader, const UINT64 offset, const UINT64 maxUnpackedSize)
{
    UINT8 properties = 0;
    UINT32 dictionarySize = 0;
    UINT64 unpackedSize = 0;
    if (!reader.read(offset, properties)
        || !reader.read(offset + sizeof(properties), dictionarySize)
        || !reader.read(offset + sizeof(properties) + sizeof(dictionarySize), unpackedSize))
        return false;
    const bool isPowerOfTwo = dictionarySize != 0 && (dictionarySize & (dictionarySize - 1)) == 0;
    return properties == LZMA_DEFAULT_PROPERTIES
        && isPowerOfTwo
        && unpackedSize != 0
        && unpackedSize <= maxUnpackedSize;
}

// zlib takes its input through a pointer that isn't const, but never writes through it
static Bytef* zlibInput(const UByteArray & input)
{
    return const_cast<Bytef*>(reinterpret_cast<const Bytef*>(input.constData()));
}

USTATUS gzipDecompress(const UByteArray & input, UByteArray & output)
{
    output.clear();

    if (input.size() == 0)
        return U_SUCCESS;

    z_stream stream = { };
    stream.next_in = zlibInput(input);
    stream.avail_in = (uInt)input.size();
    stream.zalloc = Z_NULL;
    stream.zfree = Z_NULL;
    stream.opaque = Z_NULL;

    // 15 for the maximum history buffer, 16 for gzip only input
    int ret = inflateInit2(&stream, 15U | 16U);
    if (ret != Z_OK)
        return U_GZIP_DECOMPRESSION_FAILED;

    const UINT64 maxSize = maxDecompressedSize((UINT64)input.size());
    while (ret == Z_OK) {
        Bytef out[0x1000] = { };
        stream.next_out = out;
        stream.avail_out = sizeof(out);

        ret = inflate(&stream, Z_NO_FLUSH);
        if (stream.avail_out != sizeof(out))
            output += UByteArray(reinterpret_cast<char*>(out), sizeof(out) - stream.avail_out);
        if ((UINT64)output.size() > maxSize)
            ret = Z_BUF_ERROR;
    }

    inflateEnd(&stream);
    return ret == Z_STREAM_END ? U_SUCCESS : U_GZIP_DECOMPRESSION_FAILED;
}

// Data can follow the stream, whose size goes to streamSize
USTATUS zlibDecompress(const UByteArray & input, UByteArray & output, UINT32* streamSize)
{
    output.clear();

    if (input.size() == 0)
        return U_SUCCESS;

    z_stream stream = { };
    stream.next_in = zlibInput(input);
    stream.avail_in = (uInt)input.size();
    stream.zalloc = Z_NULL;
    stream.zfree = Z_NULL;
    stream.opaque = Z_NULL;

    // 15 for the maximum history buffer
    int ret = inflateInit2(&stream, 15U);
    if (ret != Z_OK)
        return U_ZLIB_DECOMPRESSION_FAILED;

    const UINT64 maxSize = maxDecompressedSize((UINT64)input.size());
    while (ret == Z_OK) {
        Bytef out[0x1000] = { };
        stream.next_out = out;
        stream.avail_out = sizeof(out);

        ret = inflate(&stream, Z_NO_FLUSH);
        if (stream.avail_out != sizeof(out))
            output += UByteArray(reinterpret_cast<char*>(out), sizeof(out) - stream.avail_out);
        if ((UINT64)output.size() > maxSize)
            ret = Z_BUF_ERROR;
    }

    inflateEnd(&stream);
    if (streamSize)
        *streamSize = (UINT32)(input.size() - stream.avail_in);
    return ret == Z_STREAM_END ? U_SUCCESS : U_ZLIB_DECOMPRESSION_FAILED;
}

USTATUS cseLzmaDecompress(const UByteArray & compressed, UINT32 & dictionarySize, UByteArray & decompressed)
{
    const int gapSize = 3;
    if (compressed.size() <= (int)LZMA_HEADER_SIZE + gapSize
        || compressed.mid(LZMA_HEADER_SIZE, gapSize) != UByteArray(gapSize, '\x00'))
        return U_CUSTOMIZED_DECOMPRESSION_FAILED;

    UINT8 algorithm = COMPRESSION_ALGORITHM_UNKNOWN;
    const USTATUS result =
        decompress(compressed.left(LZMA_HEADER_SIZE) + compressed.mid(LZMA_HEADER_SIZE + gapSize),
                   EFI_CUSTOMIZED_COMPRESSION, algorithm, dictionarySize, decompressed);
    if (result == U_SUCCESS && algorithm != COMPRESSION_ALGORITHM_LZMA)
        return U_CUSTOMIZED_DECOMPRESSION_FAILED;
    return result;
}

// An entry of the table of pages: the page's offset in the low 25 bits, and its kind in the bits above them
#define CSE_HUFFMAN_PAGE_OFFSET_MASK 0x1FFFFFF
#define CSE_HUFFMAN_PAGE_KIND_SHIFT  25
#define CSE_HUFFMAN_CODE_PAGE        0x20
#define CSE_HUFFMAN_DATA_PAGE        0x60

// A page of a CSE Huffman module, or a chunk of an older one, is a stream of codewords, highest bit first, that
// gives exactly the size of the page. Bits behind the last codeword are unused. A symbol without bytes is one that
// nobody knows
template <typename Range>
static bool huffmanPage(const UByteArray & packed, const Range* ranges, const UINT16* offsets,
                        const UINT8* symbols, std::vector<UINT8> & page)
{
    const UINT64 bitCount = (UINT64)packed.size() * 8;
    UINT64 position = 0;
    size_t filled = 0;
    while (filled < page.size()) {
        // The next 32 bits, with zeros behind the end of the data. They begin at any bit of the first byte, so
        // they lie in five bytes
        const UINT32 windowBytes = 5;
        UINT64 window = 0;
        for (UINT32 i = 0; i < windowBytes; i++) {
            const UINT64 byte = position / 8 + i;
            UINT8 next = 0;
            if (byte < (UINT64)packed.size())
                next = (UINT8)packed.at((int)byte);
            window = window << 8 | next;
        }
        const UINT32 bits = (UINT32)(window >> (8 - position % 8));

        // Every value falls into a range, as the last one begins at 0
        const Range* range = ranges;
        while (bits < range->begin)
            range++;
        position += range->length;
        const UINT32 symbol = range->firstSymbol + range->highest - (bits >> (32 - range->length));
        const size_t length = offsets[symbol + 1] - offsets[symbol];
        if (length == 0 || position > bitCount || length > page.size() - filled)
            return false;
        memcpy(&page[filled], symbols + offsets[symbol], length);
        filled += length;
    }
    return true;
}

bool meHuffmanDecompress(const UByteArray & packed, const bool me6Codes, const bool isData, const UINT32 size,
                         UByteArray & unpacked)
{
    unpacked.clear();
    const ME_HUFFMAN_TABLES & tables = me6Codes ? me6HuffmanTables : me7HuffmanTables;
    const ME_HUFFMAN_SYMBOLS & symbols = isData ? tables.data : tables.code;
    std::vector<UINT8> chunk(size);
    if (size == 0 || !huffmanPage(packed, tables.ranges, symbols.offsets, symbols.bytes, chunk))
        return false;
    unpacked = UByteArray(reinterpret_cast<const char*>(&chunk[0]), (int)size);
    return true;
}

USTATUS cseHuffmanDecompress(const UByteArray & compressed, const UINT32 decompressedSize, const bool me11Codes,
                             UByteArray & decompressed)
{
    // A table of one entry per page goes first: the page's offset behind the table in the low 25 bits, and in the
    // high ones whether the page is packed with the code symbols or the data symbols
    decompressed.clear();
    const UINT32 pageCount = decompressedSize / CSE_HUFFMAN_PAGE_SIZE;
    std::vector<UINT32> pages;
    if (pageCount == 0
        || decompressedSize % CSE_HUFFMAN_PAGE_SIZE != 0
        || !ByteReader(compressed).readArray(0, pageCount, pages))
        return U_HUFFMAN_DECOMPRESSION_FAILED;

    const CSE_HUFFMAN_TABLES & tables = me11Codes ? me11HuffmanTables : me12HuffmanTables;
    const UByteArray packed = compressed.mid(pageCount * (int)sizeof(UINT32));
    UByteArray unpacked;
    std::vector<UINT8> page(CSE_HUFFMAN_PAGE_SIZE);
    for (UINT32 i = 0; i < pageCount; i++) {
        const UINT32 start = pages[i] & CSE_HUFFMAN_PAGE_OFFSET_MASK;
        const UINT32 end = i + 1 < pageCount ? pages[i + 1] & CSE_HUFFMAN_PAGE_OFFSET_MASK : (UINT32)packed.size();
        const UINT32 kind = pages[i] >> CSE_HUFFMAN_PAGE_KIND_SHIFT;
        const bool isKnownKind = kind == CSE_HUFFMAN_CODE_PAGE || kind == CSE_HUFFMAN_DATA_PAGE;
        const UINT8* symbols = tables.dataSymbols;
        if (kind == CSE_HUFFMAN_CODE_PAGE)
            symbols = tables.codeSymbols;
        if (!isKnownKind
            || start >= end
            || end > (UINT32)packed.size()
            || !huffmanPage(packed.mid((int)start, (int)(end - start)), tables.ranges, tables.offsets, symbols,
                            page))
            return U_HUFFMAN_DECOMPRESSION_FAILED;
        unpacked += UByteArray(reinterpret_cast<const char*>(&page[0]), CSE_HUFFMAN_PAGE_SIZE);
    }
    decompressed = unpacked;
    return U_SUCCESS;
}

static void* allocateForBrotli(void* memory, size_t size)
{
    *static_cast<UINT64*>(memory) += size;
    return malloc(size);
}

static void freeForBrotli(void*, void* bytes)
{
    free(bytes);
}

USTATUS brotliDecompress(const UByteArray & input, UByteArray & output, UINT64* memory)
{
    output.clear();
    UINT64 allocated = 0;
    if (memory)
        *memory = 0;

    if (input.size() == 0)
        return U_SUCCESS;

    const uint8_t* next_in = reinterpret_cast<const uint8_t*>(input.data());
    size_t avail_in = input.size();

    BrotliDecoderStateStruct* decoder = BrotliDecoderCreateInstance(allocateForBrotli, freeForBrotli, &allocated);
    if (decoder == nullptr)
        return U_BROTLI_DECOMPRESSION_FAILED;

    BrotliDecoderResult ret = BROTLI_DECODER_RESULT_NEEDS_MORE_OUTPUT;
    BROTLI_BOOL ret_param = BrotliDecoderSetParameter(decoder, BROTLI_DECODER_PARAM_LARGE_WINDOW, 1);
    const UINT64 maxSize = maxDecompressedSize((UINT64)input.size());
    if (ret_param != BROTLI_FALSE) {
        while (ret == BROTLI_DECODER_RESULT_NEEDS_MORE_OUTPUT) {
            uint8_t out[0x1000] = { };
            uint8_t* next_out = out;
            size_t avail_out = sizeof(out);

            ret = BrotliDecoderDecompressStream(decoder, &avail_in, &next_in, &avail_out, &next_out, NULL);
            if (avail_out != sizeof(out))
                output += UByteArray(reinterpret_cast<char*>(out), (UINT32)(sizeof(out) - avail_out));
            if ((UINT64)output.size() > maxSize)
                ret = BROTLI_DECODER_RESULT_ERROR;
        }
    }

    BrotliDecoderDestroyInstance(decoder);
    if (memory)
        *memory = allocated;

    return ret == BROTLI_DECODER_RESULT_SUCCESS ? U_SUCCESS : U_BROTLI_DECOMPRESSION_FAILED;
}

bool isXzStream(const ByteReader & reader, const UINT64 offset)
{
    static const UINT8 magic[] = { 0xFD, '7', 'z', 'X', 'Z', 0x00 };
    std::vector<UINT8> bytes;
    if (!reader.readArray(offset, sizeof(magic), bytes))
        return false;
    return memcmp(&bytes[0], magic, sizeof(magic)) == 0;
}

// The largest dictionary an XZ stream may ask for: the largest of the presets of the xz tool
#define XZ_MAX_DICTIONARY_SIZE 0x4000000

USTATUS xzDecompress(const UByteArray & input, UByteArray & output)
{
    output.clear();
    if (input.isEmpty())
        return U_XZ_DECOMPRESSION_FAILED;

    xz_crc32_init();
    struct xz_dec* decoder = xz_dec_init(XZ_DYNALLOC, XZ_MAX_DICTIONARY_SIZE);
    if (decoder == NULL)
        return U_XZ_DECOMPRESSION_FAILED;

    struct xz_buf buffer;
    buffer.in = reinterpret_cast<const uint8_t*>(input.constData());
    buffer.in_pos = 0;
    buffer.in_size = input.size();
    const UINT64 maxSize = maxDecompressedSize((UINT64)input.size());
    enum xz_ret result = XZ_OK;
    while (result == XZ_OK) {
        uint8_t out[0x1000] = { };
        buffer.out = out;
        buffer.out_pos = 0;
        buffer.out_size = sizeof(out);
        result = xz_dec_run(decoder, &buffer);
        output += UByteArray(reinterpret_cast<const char*>(out), (UINT32)buffer.out_pos);
        if ((UINT64)output.size() > maxSize)
            result = XZ_MEMLIMIT_ERROR;
    }
    xz_dec_end(decoder);

    // The decoder stops behind the stream, so whatever follows it is left in the input
    if (result != XZ_STREAM_END || buffer.in_pos != buffer.in_size) {
        output.clear();
        return U_XZ_DECOMPRESSION_FAILED;
    }
    return U_SUCCESS;
}

UString fourCC(const UINT32 value)
{
    const UINT8 byte0 = (UINT8)(value & 0xFF);
    const UINT8 byte1 = (UINT8)((value & 0xFF00) >> 8);
    const UINT8 byte2 = (UINT8)((value & 0xFF0000) >> 16);
    const UINT8 byte3 = (UINT8)((value & 0xFF000000) >> 24);
    return usprintf("%c%c%c%c", byte0, byte1, byte2, byte3);
}

/*
 * Creates the OSI Fletcher checksum. See 8473-1, Appendix C, section C.3.
 * The checksum field of the passed PDU does not need to be reset to zero.
 *
 * The "Fletcher Checksum" was proposed in a paper by John G. Fletcher of
 * Lawrence Livermore Labs.  The Fletcher Checksum was proposed as an
 * alternative to cyclical redundancy checks because it provides error-
 * detection properties similar to cyclical redundancy checks but at the
 * cost of a simple summation technique.  Its characteristics were first
 * published in IEEE Transactions on Communications in January 1982.  One
 * version has been adopted by ISO for use in the class-4 transport layer
 * of the network protocol.
 *
 */
UINT32 fletcher32(const UByteArray & img)
{
    UINT32 c0;
    UINT32 c1;
    UINT32 checksum;
    INTN index;
    const UINT16* pptr = reinterpret_cast<const UINT16*>(img.constData());

    INTN length = img.size() / 2;

    c0 = 0xFFFF;
    c1 = 0xFFFF;

    while (length) {
        index = length >= 359 ? 359 : length;
        length -= index;
        do {
            c0 += readUnaligned(pptr);
            pptr++;
            c1 += c0;
        } while (--index);
        c0 = (c0 & 0xFFFF) + (c0 >> 16);
        c1 = (c1 & 0xFFFF) + (c1 >> 16);
    }

    if (img.size() % 2) {
        c0 += static_cast<UINT8>(img.at(img.size() - 1));
        c1 += c0;
        c0 = static_cast<UINT16>(c0) + (c0 >> 16);
        c1 = static_cast<UINT16>(c1) + (c1 >> 16);
    }

    /* Sums[0,1] mod 64K + overflow */
    c0 = (c0 & 0xFFFF) + (c0 >> 16);
    c1 = (c1 & 0xFFFF) + (c1 >> 16);
    checksum = (c1 << 16) | c0;

    return checksum;
}

// A DER element: the tag, the length in its short form or in its long one, then the contents
static std::string derElement(const char tag, const std::string & contents)
{
    std::string length;
    if (contents.size() < 0x80) {
        length = std::string(1, (char)contents.size());
    }
    else {
        for (size_t rest = contents.size(); rest != 0; rest >>= 8)
            length.insert(length.begin(), (char)(rest & 0xFF));
        length.insert(length.begin(), (char)(0x80 | length.size()));
    }
    return std::string(1, tag) + length + contents;
}

// A DER INTEGER is signed and has no leading zero bytes, so an unsigned number whose top bit is set gets one
static std::string derUnsignedInteger(const std::string & bigEndian)
{
    const size_t first = bigEndian.find_first_not_of('\0');
    std::string value = (first == std::string::npos) ? std::string(1, '\0') : bigEndian.substr(first);
    if ((UINT8)value[0] & 0x80)
        value.insert(value.begin(), '\0');
    return derElement(0x02, value);
}

// The SubjectPublicKeyInfo of an algorithm and a key, Base64 encoded in PEM lines of 64 characters. The key
// is a BIT STRING, which starts with the number of bits unused in its last byte
static UByteArray publicKeyPem(const std::string & algorithm, const std::string & key)
{
    const std::string der =
        derElement(0x30, derElement(0x30, algorithm) + derElement(0x03, std::string(1, '\0') + key));
    static const char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string base64;
    for (size_t i = 0; i < der.size(); i += 3) {
        UINT32 group = (UINT32)(UINT8)der[i] << 16;
        if (i + 1 < der.size())
            group |= (UINT32)(UINT8)der[i + 1] << 8;
        if (i + 2 < der.size())
            group |= (UINT8)der[i + 2];
        base64 += alphabet[(group >> 18) & 0x3F];
        base64 += alphabet[(group >> 12) & 0x3F];
        base64 += (i + 1 < der.size()) ? alphabet[(group >> 6) & 0x3F] : '=';
        base64 += (i + 2 < der.size()) ? alphabet[group & 0x3F] : '=';
    }
    std::string pem = "-----BEGIN PUBLIC KEY-----\n";
    for (size_t i = 0; i < base64.size(); i += 64)
        pem += base64.substr(i, 64) + "\n";
    pem += "-----END PUBLIC KEY-----\n";
    return UByteArray(pem.data(), (int)pem.size());
}

UByteArray rsaPublicKeyPem(const std::string & modulus, const UINT32 exponent)
{
    if (modulus.empty())
        return UByteArray();

    // rsaEncryption, 1.2.840.113549.1.1.1, with NULL parameters
    static const char rsaEncryption[] = "\x06\x09\x2A\x86\x48\x86\xF7\x0D\x01\x01\x01\x05\x00";
    std::string exponentBytes;
    for (int shift = 24; shift >= 0; shift -= 8)
        exponentBytes += (char)((exponent >> shift) & 0xFF);
    const std::string key = derElement(0x30,
                                       derUnsignedInteger(std::string(modulus.rbegin(), modulus.rend()))
                                           + derUnsignedInteger(exponentBytes));
    return publicKeyPem(std::string(rsaEncryption, sizeof(rsaEncryption) - 1), key);
}

// UEFI RSA2048/SHA256 certificates and AMI key files keep a 256-byte big-endian modulus and no exponent, which
// is 65537. The parsers only compare such keys with the leaked ones: anyone can sign firmware with a leaked key
UByteArray rsa2048PublicKeyPem(const UINT8* modulus)
{
    const std::string bigEndian(reinterpret_cast<const char*>(modulus), 256);
    return rsaPublicKeyPem(std::string(bigEndian.rbegin(), bigEndian.rend()), RSA2048_SHA256_SECTION_EXPONENT);
}

UByteArray eccPublicKeyPem(const std::string & qx, const std::string & qy, const bool sm2)
{
    // id-ecPublicKey, 1.2.840.10045.2.1, with the curve as its parameter: prime256v1, secp384r1 or SM2
    static const char ecPublicKey[] = "\x06\x07\x2A\x86\x48\xCE\x3D\x02\x01";
    static const char p256[] = "\x06\x08\x2A\x86\x48\xCE\x3D\x03\x01\x07";
    static const char p384[] = "\x06\x05\x2B\x81\x04\x00\x22";
    static const char sm2p256[] = "\x06\x08\x2A\x81\x1C\xCF\x55\x01\x82\x2D";
    std::string curve;
    if (qx.size() != qy.size())
        return UByteArray();
    else if (qx.size() == 32)
        curve = sm2 ? std::string(sm2p256, sizeof(sm2p256) - 1) : std::string(p256, sizeof(p256) - 1);
    else if (qx.size() == 48 && !sm2)
        curve = std::string(p384, sizeof(p384) - 1);
    else
        return UByteArray();

    // An uncompressed point is 04h, then both coordinates big-endian
    const std::string point =
        std::string(1, '\x04') + std::string(qx.rbegin(), qx.rend()) + std::string(qy.rbegin(), qy.rend());
    return publicKeyPem(std::string(ecPublicKey, sizeof(ecPublicKey) - 1) + curve, point);
}

VOID uint32ToUint24(UINT32 size, UINT8* ffsSize)
{
    ffsSize[2] = (UINT8)((size) >> 16U);
    ffsSize[1] = (UINT8)((size) >> 8U);
    ffsSize[0] = (UINT8)((size));
}

UINT32 uint24ToUint32(const UINT8* ffsSize)
{
    return (UINT32)ffsSize[0] + ((UINT32)ffsSize[1] << 8U) + ((UINT32)ffsSize[2] << 16U);
}

UString guidToUString(const EFI_GUID guid, bool convertToString)
{
    if (convertToString) {
        UString readableName = guidDatabaseLookup(guid);
        if (!readableName.isEmpty())
            return readableName;
    }

    return usprintf("%08X-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X", guid.Data1, guid.Data2, guid.Data3,
                    guid.Data4[0], guid.Data4[1], guid.Data4[2], guid.Data4[3], guid.Data4[4], guid.Data4[5],
                    guid.Data4[6], guid.Data4[7]);
}

// The numbers in the text of a GUID: three of 8, 4 and 4 digits, and eight of 2
static const int GUID_TEXT_FIELDS = 11;

bool ustringToGuid(const UString & str, EFI_GUID & guid)
{
    unsigned long data1 = 0;
    unsigned data2 = 0;
    unsigned data3 = 0;
    unsigned bytes[8] = { }; // Data4
    const int fields =
        std::sscanf(str.toLocal8Bit(), "%08lX-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X", &data1, &data2, &data3,
                    &bytes[0], &bytes[1], &bytes[2], &bytes[3], &bytes[4], &bytes[5], &bytes[6], &bytes[7]);
    if (fields != GUID_TEXT_FIELDS)
        return false;

    guid.Data1 = (UINT32)data1;
    guid.Data2 = (UINT16)data2;
    guid.Data3 = (UINT16)data3;
    for (size_t i = 0; i < sizeof(guid.Data4); i++)
        guid.Data4[i] = (UINT8)bytes[i];
    return true;
}
