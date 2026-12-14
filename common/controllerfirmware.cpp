/* controllerfirmware.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of embedded controller firmware, which FfsParser calls for what the raw area search finds.
 */

#include "controllerfirmware.h"

#include <algorithm>
#include <cstring>
#include <sstream>
#include <string>

#include "bytereader.h"
#include "crypto/ecdsa.h"
#include "crypto/rsa.h"
#include "crypto/sha2.h"
#include "ffsparser.h"
#include "hprangetable.h"
#include "intel_fit.h"
#include "messagenumbers.h"
#include "types.h"
#include "zlib/zlib.h"
#include "utility.h"

// The size of firmware that doesn't state it
#define OPEN_END UINT64_MAX

#define CONTROLLER_MIN_TEXT_SIZE 4

// Where the parts of a signed block stand. The key and the signatures are little-endian, and the signed data ends
// where the block does. The key's own signature isn't checked, as the key that made it isn't in the block
struct HpControllerLayout {
    UINT32 type;
    UINT32 keyOffset;
    UINT32 keySize;
    UINT32 signatureOffset;
    UINT32 signedOffset;
    UINT32 tableOffset;
    UINT32 codeOffset;
    bool hssKeys;
};

// clang-format off
static const HpControllerLayout hpControllerLayouts[] = {
    { 0x01F14444, 0x8, 0x100, 0x208,  0x308,  0x308,  0x330, false },
    { 0x01014444, 0x8, 0x100, 0x208,  0x308,  0x308,  0x330, false },
    { 0x01F1BBCC, 0x8, 0x100, 0x208,  0x308,  0x308,  0x330, false },
    { 0x01014411, 0x8, 0x100, 0x208,  0x308,  0x308,  0x330, false },
    { 0xFF00CCCC, 0xC, 0x180, 0x30C,  0x48C,  0x48C,  0x4D0, false },
    { 0xFFFFFF01, 0xC, 0x180, 0x174E, 0x18CE, 0x2C20, 0x2C60, true },
};
// clang-format on

static const HpControllerLayout* hpControllerLayout(const UINT32 type)
{
    for (size_t i = 0; i < sizeof(hpControllerLayouts) / sizeof(hpControllerLayouts[0]); i++) {
        if (hpControllerLayouts[i].type == type)
            return &hpControllerLayouts[i];
    }
    return NULL;
}

// The tag of a part as text, without the flag in its top bit, or an empty string if it isn't one
static UString hpControllerPartTag(const UINT32 tag)
{
    UString text;
    for (int shift = 24; shift >= 0; shift -= 8) {
        const char c = (char)((tag >> shift) & (shift == 24 ? 0x7F : 0xFF));
        if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')))
            return UString();
        text += UString(std::string(1, c).c_str());
    }
    return text;
}

// The parts follow each other without alignment, each directly behind its header
static UINT64 hpPartsSize(const ByteReader & reader, const UINT32 offset)
{
    HP_CONTROLLER_PARTS_HEADER header;
    if (!reader.read(offset, header) || header.Count == 0 || header.Count > HP_CONTROLLER_PARTS_MAX_COUNT)
        return 0;
    UINT64 size = sizeof(header);
    for (UINT32 i = 0; i < header.Count; i++) {
        HP_CONTROLLER_PART_HEADER part;
        if (!reader.read(offset + size, part)
            || hpControllerPartTag(part.Tag).isEmpty()
            || part.Offset != size + sizeof(part)
            || part.Size == 0
            || !reader.fits((UINT64)offset + part.Offset, part.Size)) {
            return 0;
        }
        size = (UINT64)part.Offset + part.Size;
    }
    return size;
}

static UINT64 hpSize(const ByteReader & reader, const UINT32 offset)
{
    UINT32 type = 0;
    if (!reader.read((UINT64)offset + sizeof(UINT32), type))
        return 0;
    if (type == HP_CONTROLLER_TYPE_LOADER) {
        HP_CONTROLLER_LOADER_HEADER loader;
        return reader.read(offset, loader) && loader.CodeSize != 0 ? sizeof(loader) + (UINT64)loader.CodeSize : 0;
    }
    // The controller's code holds the signature too, so an unknown type is no reason for a message
    const HpControllerLayout* layout = hpControllerLayout(type);
    HP_CONTROLLER_LOAD_TABLE table;
    if (!layout || !reader.read((UINT64)offset + layout->tableOffset, table) || table.CodeSize == 0)
        return 0;
    return (UINT64)layout->codeOffset + table.CodeSize + table.SmallBlockSize + table.DataSize;
}

// The size of the block with its signature. Only the one layout with a key in the header is known
static UINT64 smscSize(const ByteReader & reader, const UINT32 offset)
{
    SMSC_CONTROLLER_HEADER header;
    if (!reader.read(offset, header)
        || header.Version != 0
        || header.PayloadOffset != sizeof(header)
        || header.Exponent != RSA_EXPONENT
        || header.PayloadBlocks == 0) {
        return 0;
    }
    return sizeof(header)
        + (UINT64)header.PayloadBlocks * SMSC_CONTROLLER_PAYLOAD_BLOCK_SIZE
        + SMSC_CONTROLLER_KEY_SIZE;
}

static bool smscKeyboardSumValid(const ByteReader & reader, const UINT32 offset,
                                 const SMSC_KEYBOARD_HEADER & header)
{
    UINT16 sum = 0;
    UINT8 value = 0;
    for (UINT32 i = 0; i < header.CodeSize; i++) {
        if (!reader.read((UINT64)offset + SMSC_KEYBOARD_CODE_OFFSET + i, value))
            return false;
        sum += value;
    }
    return sum == header.CodeChecksum;
}

// The first bytes of the loader and of Samsung's firmware are the same everywhere, the main firmware starts with
// interrupt vectors. None of that is long, so the sum of the code has to be right too
static UINT64 smscKeyboardSize(const ByteReader & reader, const UINT32 offset)
{
    static const UINT8 loader[16] = { 0x02, 0xFF, 0x10 };
    static const UINT8 loader2[16] = { 0x12, 0x00, 0x0C, 0x7F, 0xFF, 0x7D, 0xFF, 0x7B,
                                       0x04, 0x12, 0x00, 0x08, 0x7E, 0x00, 0x7F, 0x04 };
    static const UINT8 samsung[16] = { 0x75, 0x81, 0x6F, 0x12, 0xF8, 0x19, 0xE4, 0xF8,
                                       0x90, 0x7F, 0x1D, 0xE0, 0x30, 0xE2, 0x02, 0x80 };
    SMSC_KEYBOARD_HEADER header;
    if (!reader.read(offset, header))
        return 0;
    UINT64 size = (UINT64)SMSC_KEYBOARD_CODE_OFFSET + header.CodeSize;
    if (memcmp(header.Code, samsung, sizeof(samsung)) == 0) {
        if (header.CodeSize > SMSC_KEYBOARD_SAMSUNG_MAX_CODESIZE)
            return 0;
        size = SMSC_KEYBOARD_SAMSUNG_SIZE;
    }
    else if (header.CodeSize >= SMSC_KEYBOARD_MAIN_MIN_SIZE) {
        static const UINT8 vectorEnd[5] = { 0 };
        for (UINT32 i = 0; i < SMSC_KEYBOARD_MAIN_VECTORS; i++) {
            const UINT8* vector = header.Code + 3 + i * 8;
            if (vector[0] != 0x02 || memcmp(vector + 3, vectorEnd, sizeof(vectorEnd)) != 0)
                return 0;
        }
    }
    else if ((header.CodeSize != SMSC_KEYBOARD_LOADER_SIZE || memcmp(header.Code, loader, sizeof(loader)) != 0)
             && (header.CodeSize != SMSC_KEYBOARD_LOADER2_SIZE
                 || memcmp(header.Code, loader2, sizeof(loader2)) != 0)) {
        return 0;
    }
    return smscKeyboardSumValid(reader, offset, header) ? size : 0;
}

// Where the parts of Microchip's firmware stand. Offsets into the tail count from its start
struct MicrochipLayout {
    UINT32 codeOffset;
    UINT32 codeSize;
    UINT32 tailSize;
    UINT32 hashSize;         // 0 without hashes
    UINT32 headerHashOffset; // The hash covers the header up to here
    UINT32 codeHashOffset;   // In the tail, the hash covers the code and the tail up to here
    UINT32 keyOffset;        // 0 without a key
    UINT32 headerSignatureOffset;
    UINT32 codeSignatureOffset;
    UINT32 signatureSize; // 0 without signatures
    bool encrypted;
    bool unknownHashes;
};

static std::string byteString(const UByteArray & data)
{
    return std::string(data.constData(), data.size());
}

static std::string sha2Hash(const std::string & data, const UINT32 hashSize)
{
    UINT8 hash[SHA384_HASH_SIZE] = { 0 };
    if (hashSize == SHA384_HASH_SIZE)
        sha384(data.data(), (unsigned long)data.size(), hash);
    else
        sha256(data.data(), (unsigned long)data.size(), hash);
    return std::string(reinterpret_cast<const char*>(hash), hashSize);
}

static bool microchipLayout(const ByteReader & reader, const UINT32 offset, MicrochipLayout & layout)
{
    MICROCHIP_CONTROLLER_HEADER header;
    if (!reader.read(offset, header) || header.CodeBlocks == 0 || header.Version > 3)
        return false;
    layout = MicrochipLayout();
    layout.codeOffset = header.CodeOffset;
    layout.codeSize = (UINT32)header.CodeBlocks * (header.Version > 1 ? 128 : 64);
    layout.encrypted = (header.Flags[1] & MICROCHIP_FLAG_ENCRYPTED) != 0;
    if (header.Version == 0 && header.CodeOffset == 0x40) {
        layout.tailSize = sizeof(UINT32);
        return true;
    }
    if (header.Version > 1) {
        if (header.CodeOffset != 0x140 && (header.Version != 3 || header.CodeOffset != 0x180))
            return false;
        layout.hashSize = SHA384_HASH_SIZE;
        layout.headerHashOffset = 0xB0;
        layout.codeHashOffset = header.CodeOffset == 0x140 ? 0xE0 : 0x160;
        layout.tailSize = layout.codeHashOffset + SHA384_HASH_SIZE;
        if (header.Version == 3) {
            // Firmware that isn't signed keeps the place of the key and the signatures, with zeros in it
            char key[2 * SHA384_HASH_SIZE];
            if (!reader.read((UINT64)offset + 0x50, key))
                return false;
            layout.tailSize += sizeof(key);
            if (std::string(key, sizeof(key)) != std::string(sizeof(key), '\0')) {
                layout.keyOffset = 0x50;
                layout.headerSignatureOffset = 0xE0;
                layout.codeSignatureOffset = layout.codeHashOffset + SHA384_HASH_SIZE;
                layout.signatureSize = 2 * SHA384_HASH_SIZE;
            }
        }
        return true;
    }
    if (header.CodeOffset != (header.Version == 0 ? 0x80U : 0xC0U))
        return false;
    layout.hashSize = SHA256_HASH_SIZE;
    layout.headerHashOffset = 0x40;
    layout.codeHashOffset = layout.encrypted || header.Version == 1 ? 0x40 : 0;
    layout.tailSize = layout.codeHashOffset + SHA256_HASH_SIZE;
    layout.unknownHashes = (header.Flags[1] & MICROCHIP_FLAG_UNKNOWN_HASHES) != 0;

    // Nothing but the header's hash tells encrypted firmware with signatures in place of the hashes from the other
    char start[0x40];
    char hash[SHA256_HASH_SIZE];
    if (!reader.read(offset, start) || !reader.read((UINT64)offset + sizeof(start), hash))
        return false;
    if (header.Version == 0
        && layout.encrypted
        && std::string(hash, sizeof(hash)) != sha2Hash(std::string(start, sizeof(start)), SHA256_HASH_SIZE)) {
        layout.hashSize = 0;
        layout.headerSignatureOffset = layout.headerHashOffset;
        layout.codeSignatureOffset = layout.codeHashOffset;
        layout.signatureSize = 2 * SHA256_HASH_SIZE;
        layout.tailSize = layout.codeHashOffset + layout.signatureSize;
    }
    return true;
}

static UINT64 microchipSize(const ByteReader & reader, const UINT32 offset)
{
    MicrochipLayout layout;
    return microchipLayout(reader, offset, layout) ? (UINT64)layout.codeOffset + layout.codeSize + layout.tailSize
                                                   : 0;
}

// The place of ITE's marker in the firmware, or 0 if there is none. Firmware for the 8051 starts with a jump or a
// few other instructions, newer firmware with a table of jumps
static UINT32 iteMarkerOffset(const ByteReader & reader, const UINT32 offset)
{
    UINT32 markerOffset = ITE_MARKER_OFFSET2;
    UINT8 start = 0;
    for (UINT32 i = 0; i < ITE_JUMP_TABLE_MIN_ENTRIES; i++) {
        if (!reader.read((UINT64)offset + i * sizeof(UINT32), start))
            return 0;
        if (start != ITE_JUMP_TABLE_ENTRY_START) {
            if (i != 0 || (start != 0x01 && start != 0x02 && start != 0x21 && start != 0xC5))
                return 0;
            markerOffset = ITE_MARKER_OFFSET;
            break;
        }
    }
    ITE_MARKER marker;
    const bool valid = reader.read((UINT64)offset + markerOffset, marker)
        && marker.Signature == ITE_MARKER_SIGNATURE
        && marker.Signature2 == 0xA5A5
        && (marker.Signature3 == 0x1285 || marker.Signature3 == 0x3087)
        && marker.Signature4 == 0xAA
        && marker.Signature5 == 0x5555;
    return valid ? markerOffset : 0;
}

static bool readIteCodeHeader(const ByteReader & reader, const UINT64 offset, ITE_CODE_HEADER & header)
{
    return reader.read(offset + ITE_CODE_HEADER_OFFSET, header) && header.Signature == ITE_CODE_HEADER_SIGNATURE;
}

static bool isBcd(const UINT8 value, const UINT8 first, const UINT8 last)
{
    return (value & 0x0F) <= 9 && value >= first && value <= last;
}

// The date as text, or an empty string if it isn't one
static UString eneDateText(const UINT8* date)
{
    if (date[0] != 0x20
        || !isBcd(date[1], 0x00, 0x99)
        || !isBcd(date[2], 0x01, 0x12)
        || !isBcd(date[3], 0x01, 0x31))
        return UString();
    return usprintf("%02X.%02X.%02X%02X", date[3], date[2], date[0], date[1]);
}

static UINT64 eneSize(const ByteReader & reader, const UINT32 offset)
{
    ENE_HEADER header;
    ENE_HARU_HEADER haru;
    if (!reader.read((UINT64)offset + ENE_HEADER_OFFSET, header)
        || !reader.read(offset, haru)
        || !isBcd(header.Version, 0x00, 0x99)
        || eneDateText(header.Date).isEmpty())
        return 0;

    const std::string family(header.ChipFamily, sizeof(header.ChipFamily));
    const bool noFamily = family == std::string(sizeof(header.ChipFamily), '\0');
    if (haru.Code[0] == 0x80)
        return noFamily && std::string(haru.Name, sizeof(haru.Name)) == ENE_HARU_NAME ? ENE_SIZE : 0;
    if (haru.Code[0] != 0x02)
        return 0;
    if (noFamily || family == "905x")
        return ENE_SIZE;
    return family == "904x" || family == "954x" || family == "9800" ? ENE_SIZE_LARGE : 0;
}

static bool isBlank(const UByteArray & data, const UINT64 offset, const UINT64 size)
{
    const char first = data.at((int)offset);
    if (first != '\xFF' && first != '\0')
        return false;
    for (UINT64 i = offset + 1; i < offset + size; i++) {
        if (data.at((int)i) != first)
            return false;
    }
    return true;
}

static UINT64 iteSize(const ByteReader & reader, const UINT32 offset)
{
    const UINT32 markerOffset = iteMarkerOffset(reader, offset);
    if (markerOffset == 0)
        return 0;
    ITE_CODE_HEADER header;
    if (readIteCodeHeader(reader, (UINT64)offset + markerOffset, header))
        return header.CodeOffset != 0 ? header.CodeOffset : (UINT64)header.CodeSize + header.SignatureSize;
    return OPEN_END;
}

// The chips that controller firmware names in its texts. The last two run firmware of their own, which the code of
// a controller can hold too, so their names count only for blocks that aren't a controller's
static const struct {
    const char* text;
    const char* vendor;
    bool controller;
} controllerChips[] = {
    { "NPCE586h", "Nuvoton ", true }, { "NPCX998H", "Nuvoton ", true },  { "NPCX4MNX", "Nuvoton ", true },
    { "NPCD324H", "Nuvoton ", true }, { "MEC1322", "Microchip ", true }, { "MEC1324", "Microchip ", true },
    { "LPC55S16", "NXP ", false },    { "PN7462AU", "NXP ", false },
};

static int findText(const UByteArray & data, const char* text, const int from = 0)
{
    return data.indexOf(UByteArray(text, (int)std::string(text).size()), from);
}

struct ControllerKind {
    bool superIo;
    bool embeddedController;
    UString chip;
    UString chipVendor;
};

// No field tells what the firmware is for, but its texts do. A Super I/O prints its version like this. A few
// embedded controllers do too, but only they handle batteries
static ControllerKind controllerKind(const UByteArray & code)
{
    ControllerKind kind;
    kind.superIo = findText(code, "FW version:") >= 0 && findText(code, "attery") < 0;
    kind.embeddedController = !kind.superIo && findText(code, "EC ") >= 0;
    for (size_t i = 0; i < sizeof(controllerChips) / sizeof(controllerChips[0]); i++) {
        if (controllerChips[i].controller == (kind.superIo || kind.embeddedController)
            && findText(code, controllerChips[i].text) >= 0) {
            kind.chip = UString(controllerChips[i].text);
            kind.chipVendor = UString(controllerChips[i].vendor);
            break;
        }
    }
    return kind;
}

// The date the compiler left in the firmware, which the linker puts in front of the text that prints it. Libraries
// have such a date too, but print it with a text that starts with their name
static UString controllerCompileDate(const UByteArray & data)
{
    const int dateSize = 11;
    int end = findText(data, "\nCompile ");
    while (end > 0 && data.at(end - 1) == '\0')
        end--;
    if (end < dateSize)
        return UString();
    const std::string date(data.constData() + end - dateSize, dateSize);
    for (int i = 0; i < dateSize; i++) {
        const char c = date[i];
        const bool digit = c >= '0' && c <= '9';
        const bool letter = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
        // "Jul  4 2026"
        if (i < 3 ? !letter : i == 3 || i == 6 ? c != ' ' : !digit && !(i == 4 && c == ' '))
            return UString();
    }
    return UString(date.c_str());
}

// The name and version that the loader prints, "HP EpSC 24 L1 FW v14.00.00.00", next to those of other parts
static UString hpControllerLoaderVersion(const UByteArray & data)
{
    for (int found = findText(data, "HP EpSC"); found >= 0; found = findText(data, "HP EpSC", found + 1)) {
        std::string text;
        for (int i = found; i < (int)data.size() && data.at(i) >= ' ' && data.at(i) <= '~' && text.size() < 64;
             i++)
            text += data.at(i);
        if (text.find(" FW v") != std::string::npos)
            return UString(text.c_str());
    }
    return UString();
}

static UINT32 sumOfBytes(const UByteArray & data, const UINT32 offset, const UINT32 size)
{
    UINT32 sum = 0;
    for (UINT32 i = offset; i < offset + size; i++)
        sum += (UINT8)data.at((int)i);
    return sum;
}

static UINT64 keyboardSize(const ByteReader & reader, const UINT32 offset)
{
    KEYBOARD_CONTROLLER_HEADER header;
    if (!reader.read(offset, header) || header.CodeWords == 0)
        return 0;
    UINT32 sum = 0;
    const UINT8* bytes = reinterpret_cast<const UINT8*>(&header);
    for (size_t i = 0; i < offsetof(KEYBOARD_CONTROLLER_HEADER, HeaderChecksum); i++)
        sum += bytes[i];
    return sum == header.HeaderChecksum ? sizeof(header) + (UINT64)header.CodeWords * sizeof(UINT16) : 0;
}

// The tables end in front of blank bytes. Without those nothing tells where they end, so the firmware ends in
// front of them
static UINT64 insydeKeyboardSize(const ByteReader & reader, const UINT32 offset)
{
    INSYDE_KEYBOARD_HEADER header;
    if (!reader.read(offset, header)
        || header.Unknown2 != 0
        || header.Unknown4 != 1
        || header.Unknown6 != 4
        || header.Size <= sizeof(header))
        return 0;
    UINT32 blank = 0;
    UINT8 last = 0;
    UINT8 value = 0;
    for (UINT32 i = 0; i < INSYDE_KEYBOARD_MAX_TABLES_SIZE + INSYDE_KEYBOARD_BLANK_SIZE; i++) {
        if (!reader.read((UINT64)offset + header.Size + i, value))
            break;
        blank = value != 0xFF && value != 0 ? 0 : value == last ? blank + 1 : 1;
        last = value;
        if (blank == INSYDE_KEYBOARD_BLANK_SIZE)
            return (UINT64)header.Size + i + 1 - blank;
    }
    return header.Size;
}

// The rows of Cypress's firmware, up to the first one that isn't valid
struct CypressRows {
    UINT64 size; // With the silicon ID in front and the line break behind them
    UINT32 count;
    UINT32 first;
    UINT32 last;
    UINT32 dataSize;
};

static CypressRows cypressRows(const ByteReader & reader, const UINT32 offset)
{
    CypressRows rows = { };
    UINT64 rowOffset = (UINT64)offset + sizeof(CYPRESS_FIRMWARE_HEADER);
    CYPRESS_ROW_HEADER row;
    while (reader.read(rowOffset, row) && row.Start[0] == '\r' && row.Start[1] == '\n' && row.Start[2] == ':') {
        const UINT32 number = row.Number[0] << 8 | row.Number[1];
        const UINT32 size = row.Size[0] << 8 | row.Size[1];
        if (size == 0 || size > CYPRESS_MAX_ROW_SIZE)
            break;
        UINT8 sum = row.Array + row.Number[0] + row.Number[1] + row.Size[0] + row.Size[1];
        UINT8 value = 0;
        bool fits = true;
        for (UINT32 i = 0; fits && i < size + sizeof(UINT8); i++) {
            fits = reader.read(rowOffset + sizeof(row) + i, value);
            sum += value;
        }
        if (!fits || sum != 0)
            break;
        if (rows.count == 0)
            rows.first = number;
        rows.last = number;
        rows.count++;
        rows.dataSize += size;
        rowOffset += sizeof(row) + size + sizeof(UINT8);
    }

    // Some files end with the colon of a row that doesn't follow
    UINT8 end[3] = { 0 };
    UINT8 next = 0xFF;
    if (reader.read(rowOffset, end)
        && end[2] == ':'
        && (!reader.read(rowOffset + sizeof(end), next) || next == 0xFF))
        rowOffset++;
    rows.size = rowOffset + 2 - offset;
    return rows;
}

static UINT64 cypressSize(const ByteReader & reader, const UINT32 offset)
{
    CYPRESS_FIRMWARE_HEADER header;
    if (!reader.read(offset, header) || header.Zero[0] != 0 || header.Zero[1] != 0)
        return 0;
    const CypressRows rows = cypressRows(reader, offset);
    return rows.count >= CYPRESS_MIN_ROW_COUNT ? rows.size : 0;
}

static bool isInfineonFirmware(const ByteReader & reader, const UINT64 offset)
{
    INFINEON_FIRMWARE_HEADER header;
    return reader.read(offset, header)
        && header.Signature == INFINEON_FIRMWARE_SIGNATURE
        && header.Signature2 == INFINEON_FIRMWARE_SIGNATURE2
        && header.Signature3 == 0x50445343UL; // CSDP
}

// Whether the footer at the offset is the one of firmware that starts at this address
static bool readInfineonFooter(const ByteReader & reader, const UINT64 offset, const UINT32 start,
                               INFINEON_FIRMWARE_FOOTER & footer)
{
    return reader.read(offset, footer)
        && footer.Signature == INFINEON_FOOTER_SIGNATURE
        && footer.Start == start
        && footer.CodeStart == (UINT64)start + 0x500
        && footer.Size == (UINT64)footer.CodeSize + 0x500
        && footer.Size <= INFINEON_FIRMWARE_MAX_SIZE;
}

// Nothing tells how far behind the firmware its footer stands. The search ends at the next firmware
static UINT64 infineonSize(const ByteReader & reader, const UINT32 offset)
{
    UINT32 start = 0;
    if (!reader.read(offset, start) || !isInfineonFirmware(reader, (UINT64)offset + sizeof(start)))
        return 0;
    INFINEON_FIRMWARE_FOOTER footer;
    UINT32 value = 0;
    for (UINT64 i = sizeof(start) + sizeof(INFINEON_FIRMWARE_HEADER); i < INFINEON_FIRMWARE_MAX_SIZE;
         i += sizeof(value)) {
        if (!reader.read(offset + i, value) || isInfineonFirmware(reader, offset + i))
            return 0;
        if (value == start + 0x500 && readInfineonFooter(reader, offset + i, start, footer) && footer.Size <= i)
            return i + sizeof(footer);
    }
    return 0;
}

// The flash of a controller with two firmwares, whose footers tell where each starts
struct InfineonFlash {
    UINT32 size;
    INFINEON_FIRMWARE_FOOTER first;
    INFINEON_FIRMWARE_FOOTER second;
};

static bool infineonFlash(const ByteReader & reader, const UINT32 offset, InfineonFlash & flash)
{
    static const UINT32 layouts[][2] = { { 0x40000, 0x1800 }, { 0x20000, 0x200 } };
    for (size_t i = 0; i < sizeof(layouts) / sizeof(layouts[0]); i++) {
        flash.size = layouts[i][0];
        const UINT64 end = (UINT64)offset + flash.size;
        INFINEON_FIRMWARE_FOOTER footer;
        if (isInfineonFirmware(reader, (UINT64)offset + layouts[i][1])
            && readInfineonFooter(reader, end - INFINEON_FLASH_FIRST_FOOTER, layouts[i][1], flash.first)
            && reader.read(end - INFINEON_FLASH_SECOND_FOOTER, footer)
            && readInfineonFooter(reader, end - INFINEON_FLASH_SECOND_FOOTER, footer.Start, flash.second)
            && isInfineonFirmware(reader, (UINT64)offset + footer.Start)
            && (UINT64)flash.first.Start + flash.first.Size <= footer.Start
            && (UINT64)footer.Start + footer.Size <= flash.size - INFINEON_FLASH_SECOND_FOOTER)
            return true;
    }
    return false;
}

static UINT64 infineonFlashSize(const ByteReader & reader, const UINT32 offset)
{
    InfineonFlash flash;
    return infineonFlash(reader, offset, flash) ? flash.size : 0;
}

static UINT64 tiFirmwareSize(const ByteReader & reader, const UINT32 offset)
{
    TI_FIRMWARE_HEADER header;
    if (!reader.read(offset, header)
        || header.Signature2 != TI_FIRMWARE_SIGNATURE2
        || header.CodeOffset < TI_FIRMWARE_MIN_CODE_OFFSET
        || header.CodeOffset > TI_FIRMWARE_MAX_CODE_OFFSET
        || header.CodeSize < TI_FIRMWARE_MIN_CODE_SIZE
        || header.CodeSize > TI_FIRMWARE_MAX_CODE_SIZE)
        return 0;
    return (UINT64)header.CodeOffset + header.CodeSize;
}

static bool readTiConfiguration(const ByteReader & reader, const UINT64 offset, const UINT16 size,
                                TI_CONFIGURATION & configuration)
{
    return size == TI_CONFIGURATION_SIZE
        && reader.read(offset, configuration)
        && configuration.Zero == 0
        && configuration.Signature == TI_CONFIGURATION_SIGNATURE;
}

static UINT64 tiConfigSize(const ByteReader & reader, const UINT32 offset)
{
    TI_CONFIGURATION_HEADER header;
    TI_CONFIGURATION configuration;
    const UINT32 dataOffset = offsetof(TI_CONFIGURATION_HEADER, Configuration);
    if (!reader.read(offset, header)
        || !readTiConfiguration(reader, (UINT64)offset + dataOffset, header.Block.Size, configuration))
        return 0;
    return (UINT64)dataOffset + header.Block.Size + SHA256_HASH_SIZE;
}

// The offsets of the numbered blocks behind the first one, and where the last of them ends. Returns false if they
// aren't the stated number of data blocks and a configuration
static bool tiBlocks(const ByteReader & reader, const UINT32 offset, std::vector<UINT32> & blocks, UINT64 & end)
{
    TI_BLOCKS_HEADER header;
    if (!reader.read(offset, header)
        || header.Block.Number == 0
        || header.Block.Number > TI_MAX_BLOCKS
        || header.Block.Size <= sizeof(header.Hash))
        return false;
    end = (UINT64)offset + offsetof(TI_BLOCKS_HEADER, Hash) + header.Block.Size;
    TI_BLOCK_HEADER block;
    for (UINT32 number = 1; number <= (UINT32)header.Block.Number + 1; number++) {
        if (!reader.read(end, block) || block.Number != number || block.Size == 0)
            return false;
        blocks.push_back((UINT32)end);
        end += sizeof(block) + block.Size;
    }
    TI_CONFIGURATION configuration;
    return reader.fits(offset, end - offset)
        && readTiConfiguration(reader, blocks.back() + sizeof(block), block.Size, configuration);
}

// Some firmware has a hash of all of it at the end, other firmware has something else there
static UINT64 tiBlocksSize(const ByteReader & reader, const UINT32 offset)
{
    std::vector<UINT32> blocks;
    UINT64 end = 0;
    if (!tiBlocks(reader, offset, blocks, end))
        return 0;
    std::vector<char> firmware, hash;
    if (reader.readArray(offset, end - offset, firmware)
        && reader.readArray(end, SHA256_HASH_SIZE, hash)
        && std::string(hash.begin(), hash.end())
            == sha2Hash(std::string(firmware.begin(), firmware.end()), SHA256_HASH_SIZE))
        end += SHA256_HASH_SIZE;
    return end - offset;
}

// The text at the offset up to the first byte that isn't printable, without spaces around it, or an empty string
// if it is too short to tell anything
static UString printableText(const UByteArray & data, const UINT32 offset, const UINT32 maxSize)
{
    std::string text;
    for (UINT32 i = offset; i < (UINT32)data.size() && i < offset + maxSize; i++) {
        if (data.at((int)i) < ' ' || data.at((int)i) > '~')
            break;
        text += data.at((int)i);
    }
    const size_t first = text.find_first_not_of(' ');
    if (first == std::string::npos)
        return UString();
    text = text.substr(first, text.find_last_not_of(' ') - first + 1);
    return UString(text.size() < CONTROLLER_MIN_TEXT_SIZE ? "" : text.c_str());
}

static UINT8 controllerKindSubtype(const ControllerKind & kind, const UINT8 otherwise)
{
    return kind.superIo           ? (UINT8)Subtypes::SuperIoControllerFirmware
        : kind.embeddedController ? (UINT8)Subtypes::EmbeddedControllerFirmware
                                  : otherwise;
}

static UString controllerKindInfo(const ControllerKind & kind)
{
    UString info;
    if (kind.superIo || kind.embeddedController)
        info += UString("Kind: ") + UString(kind.superIo ? "Super I/O\n" : "Embedded controller\n");
    if (!kind.chip.isEmpty())
        info += UString("Chip: ") + kind.chipVendor + kind.chip + UString("\n");
    return info;
}

bool controllerSignatureValid(const std::string & key, const std::string & signature, const UByteArray & data)
{
    const std::string modulus(key.rbegin(), key.rend());
    const std::string value(signature.rbegin(), signature.rend());
    const bool rsa2048 = key.size() == 0x100;
    return rsa_check_signature(reinterpret_cast<const UINT8*>(modulus.data()), (UINT32)modulus.size(),
                               RSA_EXPONENT, reinterpret_cast<const UINT8*>(value.data()), (UINT32)value.size(),
                               rsa2048 ? TCG_SIGNATURE_SCHEME_ID_RSASSA : TCG_SIGNATURE_SCHEME_ID_RSAPSS,
                               rsa2048 ? TCG_HASH_ALGORITHM_ID_SHA256 : TCG_HASH_ALGORITHM_ID_SHA384,
                               reinterpret_cast<const UINT8*>(data.constData()), (UINT32)data.size())
        == RSA_SIGNATURE_VALID;
}

// The texts of the code tell the kind, the chip and the compile date, for firmware that isn't encrypted. Without
// them the item keeps the subtype it has
static void describeControllerCode(const UByteArray & code, CONTROLLER_FIRMWARE_INFO & item)
{
    const ControllerKind kind = controllerKind(code);
    item.subtype = controllerKindSubtype(kind, item.subtype);
    item.text = kind.chip;
    item.info += controllerKindInfo(kind);
    const UString compileDate = controllerCompileDate(code);
    if (!compileDate.isEmpty())
        item.info += UString("Compile date: ") + compileDate + UString("\n");
}

static void describeSmsc(const UByteArray & firmware, CONTROLLER_FIRMWARE_INFO & item)
{
    SMSC_CONTROLLER_HEADER header;
    (void)ByteReader(firmware).read(0, header);
    const UINT32 payloadSize = (UINT32)header.PayloadBlocks * SMSC_CONTROLLER_PAYLOAD_BLOCK_SIZE;
    const UByteArray payload = firmware.mid(sizeof(header), payloadSize);
    item.subtype = Subtypes::EmbeddedControllerFirmware;
    item.name = UString("SMSC controller firmware");
    item.headerSize = sizeof(header);
    item.tailSize = SMSC_CONTROLLER_KEY_SIZE;
    item.info = usprintf("Header version: %u\nFlags: %02X%02X%02Xh\n", header.Version, header.Flags[2],
                         header.Flags[1], header.Flags[0]);
    describeControllerCode(payload, item);
    item.info += usprintf("Load address: %08Xh\nEntry point: %08Xh\nCode size: %Xh (%u)\n", header.LoadAddress,
                          header.EntryPoint, payloadSize, payloadSize);

    // Genuine firmware can have a header signature made with another key, so only the payload's is checked
    item.publicKey = std::string(reinterpret_cast<const char*>(header.Modulus), sizeof(header.Modulus));
    const std::string stored(firmware.constData() + sizeof(header) + payloadSize, SMSC_CONTROLLER_KEY_SIZE);
    const bool valid = controllerSignatureValid(item.publicKey, stored, payload);
    item.keys = UString("RSA public key:")
        + hexBytes(item.publicKey, true)
        + UString("\nRSA signature:")
        + hexBytes(stored, true)
        + UString("\n");
    item.checks = UString("Signature: ") + UString(valid ? "valid\n" : "invalid\n");
    if (!valid)
        item.errors.push_back(
            MessageText(ControllerMessages::SmscSignatureInvalid, UString("signature is invalid")));
}

// HP's main firmware has a line such as "09/02/09 patek    Copyright 2003 - 2008 by Hewlett-Packard Company"
static void describeHpKeyboardBuild(const UByteArray & firmware, CONTROLLER_FIRMWARE_INFO & item)
{
    const int maxLineSize = 32;
    const int end = findText(firmware, "Copyright 2");
    if (end < 0)
        return;
    const int start = std::max(0, end - maxLineSize);
    const std::string line(firmware.constData() + start, end - start);
    const size_t slash = line.rfind('/');
    if (slash == std::string::npos || slash < 5 || slash + 4 > line.size() || line[slash - 3] != '/')
        return;
    const std::string date = line.substr(slash - 5, 2) + line.substr(slash - 2, 2) + line.substr(slash + 1, 2);
    if (date.find_first_not_of("0123456789") != std::string::npos)
        return;
    item.text = printableText(firmware, start + (int)slash + 4, (UINT32)(line.size() - slash - 4));
    if (!item.text.isEmpty())
        item.info += UString("Project: ") + item.text + UString("\n");
    item.info += UString("Build date: ")
        + UString((date.substr(2, 2) + "." + date.substr(0, 2) + ".20" + date.substr(4, 2)).c_str())
        + UString("\n");
}

static void describeSmscKeyboard(const UByteArray & firmware, CONTROLLER_FIRMWARE_INFO & item)
{
    SMSC_KEYBOARD_HEADER header;
    (void)ByteReader(firmware).read(0, header);
    const bool samsung = header.Code[0] == 0x75;
    item.subtype = Subtypes::KeyboardControllerFirmware;
    item.name = UString("SMSC keyboard controller firmware");
    item.headerSize = SMSC_KEYBOARD_CODE_OFFSET;
    if (findText(firmware, "MEC5004") >= 0) {
        item.text = UString("MEC5004");
        item.info = UString("Chip: SMSC MEC5004\n");
    }
    describeHpKeyboardBuild(firmware, item);
    const char* const code = samsung ? "Start code" : "Code";
    item.info += usprintf("%s size: %Xh (%u)\n%s checksum: %04Xh, valid\n", code, header.CodeSize, header.CodeSize,
                          code, header.CodeChecksum);
}

// Firmware that holds its key has signatures made with ECDSA on the curve P-384, over the bytes that the hash next
// to the signature covers. All numbers are big-endian
static bool microchipSignatureValid(const std::string & key, const std::string & signature,
                                    const std::string & data)
{
    const std::string hash = sha2Hash(data, SHA384_HASH_SIZE);
    return key.size() == 2 * ECDSA_P384_SIZE
        && signature.size() == 2 * ECDSA_P384_SIZE
        && ecdsa_check_signature(ECDSA_P384_SIZE, reinterpret_cast<const UINT8*>(key.data()),
                                 reinterpret_cast<const UINT8*>(signature.data()),
                                 reinterpret_cast<const UINT8*>(hash.data()), SHA384_HASH_SIZE)
        == ECDSA_SIGNATURE_VALID;
}

static void describeMicrochip(const UByteArray & firmware, CONTROLLER_FIRMWARE_INFO & item)
{
    const ByteReader reader(firmware);
    MICROCHIP_CONTROLLER_HEADER header;
    MicrochipLayout layout;
    (void)reader.read(0, header);
    (void)microchipLayout(reader, 0, layout);
    const UByteArray code = firmware.mid(layout.codeOffset, layout.codeSize);
    const UByteArray tail = firmware.mid(layout.codeOffset + layout.codeSize);
    item.subtype = Subtypes::EmbeddedControllerFirmware;
    item.name = UString("Microchip controller firmware");
    item.headerSize = layout.codeOffset;
    item.tailSize = layout.tailSize;
    item.info = usprintf("Header version: %u\nFlags: %02X%02X%02Xh\nEncrypted: %s\n", header.Version,
                         header.Flags[2], header.Flags[1], header.Flags[0], layout.encrypted ? "yes" : "no");
    if (!layout.encrypted)
        describeControllerCode(code, item);
    item.info += usprintf("Load address: %08Xh\nEntry point: %08Xh\nCode size: %Xh (%u)\n", header.LoadAddress,
                          header.EntryPoint, layout.codeSize, layout.codeSize);

    if (layout.hashSize == 0 && layout.signatureSize == 0) {
        UINT32 stored = 0;
        (void)ByteReader(tail).read(0, stored);
        item.info += usprintf("Code checksum: %08Xh", stored);
        const UINT32 checksum =
            (UINT32)crc32(0, reinterpret_cast<const UINT8*>(code.constData()), (uInt)code.size());
        if (layout.encrypted)
            item.info += UString("\n");
        else if (checksum == stored)
            item.info += UString(", valid\n");
        else {
            item.info += usprintf(", invalid, should be %08Xh\n", checksum);
            item.errors.push_back(MessageText(ControllerMessages::MicrochipCodeChecksumInvalid,
                                              UString("code checksum is invalid")));
        }
        return;
    }

    const std::string hashedHeader = byteString(firmware.left(layout.headerHashOffset));
    const std::string hashedCode = byteString(code + tail.left(layout.codeHashOffset));
    if (layout.unknownHashes)
        item.checks = UString("Hashes: not verified, how they are made isn't known\n");
    else if (layout.hashSize != 0) {
        const std::string headerHash = byteString(firmware.mid(layout.headerHashOffset, layout.hashSize));
        const std::string codeHash = byteString(tail.mid(layout.codeHashOffset, layout.hashSize));
        const bool headerValid = headerHash == sha2Hash(hashedHeader, layout.hashSize);
        const bool codeValid = codeHash == sha2Hash(hashedCode, layout.hashSize);
        item.keys = UString("Stored header hash:")
            + hexBytes(headerHash, true)
            + UString("\nStored code hash:")
            + hexBytes(codeHash, true)
            + UString("\n");
        item.checks = UString("Header hash: ")
            + UString(headerValid ? "valid\n" : "invalid\n")
            + UString("Code hash: ")
            + UString(codeValid ? "valid\n" : "invalid\n");
        if (!headerValid)
            item.errors.push_back(
                MessageText(ControllerMessages::MicrochipHeaderHashInvalid, UString("header hash is invalid")));
        if (!codeValid)
            item.errors.push_back(
                MessageText(ControllerMessages::MicrochipCodeHashInvalid, UString("code hash is invalid")));
    }
    if (layout.signatureSize == 0)
        return;
    const std::string headerSignature =
        byteString(firmware.mid(layout.headerSignatureOffset, layout.signatureSize));
    const std::string codeSignature = byteString(tail.mid(layout.codeSignatureOffset, layout.signatureSize));
    const UString signatures = UString("ECDSA header signature:")
        + hexBytes(headerSignature, true)
        + UString("\nECDSA code signature:")
        + hexBytes(codeSignature, true)
        + UString("\n");
    if (layout.keyOffset == 0) {
        item.keys += signatures;
        item.checks += UString("Signature: not verified, the firmware doesn't hold the key\n");
        return;
    }

    const std::string key = byteString(firmware.mid(layout.keyOffset, layout.signatureSize));
    const bool headerValid = microchipSignatureValid(key, headerSignature, hashedHeader);
    const bool codeValid = microchipSignatureValid(key, codeSignature, hashedCode);
    item.keys += UString("ECDSA public key:") + hexBytes(key, true) + UString("\n") + signatures;
    item.checks += UString("Header signature: ")
        + UString(headerValid ? "valid\n" : "invalid\n")
        + UString("Code signature: ")
        + UString(codeValid ? "valid\n" : "invalid\n");
    if (!headerValid)
        item.errors.push_back(MessageText(ControllerMessages::MicrochipHeaderSignatureInvalid,
                                          UString("header signature is invalid")));
    if (!codeValid)
        item.errors.push_back(
            MessageText(ControllerMessages::MicrochipCodeSignatureInvalid, UString("code signature is invalid")));
}

static void describeIte(const UByteArray & firmware, CONTROLLER_FIRMWARE_INFO & item)
{
    const ByteReader reader(firmware);
    const UINT32 markerOffset = iteMarkerOffset(reader, 0);
    ITE_CODE_HEADER header;
    const bool hasHeader = readIteCodeHeader(reader, markerOffset, header);
    item.subtype = Subtypes::EmbeddedControllerFirmware;
    item.name = UString("ITE controller firmware");
    // Without the header behind it the name can be longer
    item.text = printableText(firmware, markerOffset + (UINT32)sizeof(ITE_MARKER),
                              hasHeader ? ITE_NAME_SIZE : 2 * ITE_NAME_SIZE);
    if (!item.text.isEmpty())
        item.info = UString("Firmware name: ") + item.text + UString("\n");
    if (findText(firmware.mid(markerOffset + sizeof(ITE_MARKER), ITE_NAME_SIZE), "-ESIO") >= 0)
        item.subtype = Subtypes::SuperIoControllerFirmware;
    if (!hasHeader) {
        item.info += UString("Size: not stated in the firmware\n");
        return;
    }
    if (header.CodeOffset != 0) {
        item.subtype = Subtypes::ControllerFirmwareLoader;
        item.info += usprintf("Kind: Loader\nCode offset: %Xh\nCode size: %Xh (%u)\nSignature offset: %Xh\n",
                              header.CodeOffset, header.CodeSize, header.CodeSize, header.SignatureSize);
        return;
    }
    item.info += usprintf("Code size: %Xh (%u)\n", header.CodeSize, header.CodeSize);
    item.tailSize = header.SignatureSize;
    const UINT32 signatureSize = std::min(header.SignatureSize, header.Type == 2 ? 0x200U : 0x100U);
    item.keys = UString("RSA signature:")
        + hexBytes(std::string(firmware.constData() + header.CodeSize, signatureSize), true)
        + UString("\n");
    item.checks = UString("Signature: not verified, the firmware doesn't hold the key\n");
}

static void describeEne(const UByteArray & firmware, CONTROLLER_FIRMWARE_INFO & item)
{
    const ByteReader reader(firmware);
    ENE_HEADER header;
    ENE_HARU_HEADER haru;
    (void)reader.read(ENE_HEADER_OFFSET, header);
    (void)reader.read(0, haru);
    item.subtype = Subtypes::EmbeddedControllerFirmware;
    item.name = UString("ENE controller firmware");
    if (haru.Code[0] == 0x80) {
        item.text = UString(ENE_HARU_NAME);
        item.info = UString("Firmware name: ") + item.text + UString("\n");
        const UString date = eneDateText(haru.Date);
        if (!date.isEmpty())
            item.info += UString("Firmware date: ") + date + UString("\n");
    }
    else if (header.ChipFamily[0] != '\0') {
        item.text = UString(std::string(header.ChipFamily, sizeof(header.ChipFamily)).c_str());
        item.info = UString("Chip family: ") + item.text + UString("\n");
    }
    item.info += usprintf("Boot code version: %02X\nBoot code date: ", header.Version)
        + eneDateText(header.Date)
        + UString("\n");
    if (firmware.size() != ENE_SIZE_LARGE || isBlank(firmware, MSI_ENE_SIGNATURE_OFFSET, MSI_ENE_SIGNATURE_SIZE))
        return;
    item.tailSize = MSI_ENE_SIGNATURE_SIZE;
    item.checkedLater = true;
}

static bool hasInsydeText(const UByteArray & firmware)
{
    return findText(firmware, "Insyde Software Corp.") >= 0;
}

static void describeKeyboard(const UByteArray & firmware, CONTROLLER_FIRMWARE_INFO & item)
{
    KEYBOARD_CONTROLLER_HEADER header;
    (void)ByteReader(firmware).read(0, header);
    item.subtype = Subtypes::KeyboardControllerFirmware;
    item.name = UString("Keyboard controller firmware");
    item.headerSize = sizeof(header);
    if (hasInsydeText(firmware))
        item.info = UString("Vendor: Insyde\n");
    if (header.Project[0] == '$' && header.Project[KEYBOARD_CONTROLLER_PROJECT - 1] == '$') {
        const std::string project(header.Project + 1, KEYBOARD_CONTROLLER_PROJECT - 2);
        item.info += UString("Project: ") + UString(project.c_str()) + UString("\n");
        const UString version =
            printableText(firmware, offsetof(KEYBOARD_CONTROLLER_HEADER, Version), sizeof(header.Version));
        if (!version.isEmpty()) {
            item.text = version;
            item.info += UString("Version: ") + version + UString("\n");
        }
    }
    const UINT32 codeSize = header.CodeWords * (UINT32)sizeof(UINT16);
    const UINT32 checksum = sumOfBytes(firmware, sizeof(header), codeSize);
    item.info += usprintf("Header ID: %Xh\nFlags: %Xh\nCode size: %Xh (%u)\nCode checksum: %Xh", header.Signature,
                          header.Flags, codeSize, codeSize, header.CodeChecksum);
    if (checksum == header.CodeChecksum) {
        item.info += UString(", valid\n");
        return;
    }
    item.info += usprintf(", invalid, should be %Xh\n", checksum);
    item.errors.push_back(
        MessageText(ControllerMessages::KeyboardCodeChecksumInvalid, UString("code checksum is invalid")));
}

static void describeInsyde(const UByteArray & firmware, CONTROLLER_FIRMWARE_INFO & item)
{
    INSYDE_KEYBOARD_HEADER header;
    (void)ByteReader(firmware).read(0, header);
    item.subtype = Subtypes::KeyboardControllerFirmware;
    item.name = UString("Keyboard controller firmware");
    item.info = usprintf("Checked size: %Xh (%u)\n", header.Size, header.Size);
    if (hasInsydeText(firmware))
        item.info = UString("Vendor: Insyde\n") + item.info;
    const UINT32 start = offsetof(INSYDE_KEYBOARD_HEADER, Unknown2);
    if ((UINT8)sumOfBytes(firmware, start, header.Size - start) == 0) {
        item.info += UString("Checksum: valid\n");
        return;
    }
    item.info += UString("Checksum: invalid\n");
    item.errors.push_back(MessageText(ControllerMessages::InsydeChecksumInvalid, UString("checksum is invalid")));
}

static void describeCypress(const UByteArray & firmware, CONTROLLER_FIRMWARE_INFO & item)
{
    CYPRESS_FIRMWARE_HEADER header;
    (void)ByteReader(firmware).read(0, header);
    const CypressRows rows = cypressRows(ByteReader(firmware), 0);
    item.subtype = Subtypes::UsbcControllerFirmware;
    item.name = UString("Cypress USB-C controller firmware");
    item.info = usprintf("Silicon ID: %02X%02X%02X%02Xh\nNumber of rows: %u\nFirst row: %Xh\nLast row: %Xh\n"
                         "Data size: %Xh (%u)\n",
                         header.SiliconId[0], header.SiliconId[1], header.SiliconId[2], header.SiliconId[3],
                         rows.count, rows.first, rows.last, rows.dataSize, rows.dataSize);
}

static UString infineonFooterInfo(const INFINEON_FIRMWARE_FOOTER & footer)
{
    return usprintf("Start address: %Xh\nCode size: %Xh (%u)\nFirmware size: %Xh (%u)\nFirmware index: %u\n",
                    footer.Start, footer.CodeSize, footer.CodeSize, footer.Size, footer.Size, footer.Index);
}

static UString infineonVendor(const UByteArray & firmware, const UINT32 offset)
{
    return printableText(firmware, offset + (UINT32)offsetof(INFINEON_FIRMWARE_HEADER, Vendor),
                         (UINT32)sizeof(((INFINEON_FIRMWARE_HEADER*)0)->Vendor));
}

static void describeInfineon(const UByteArray & firmware, CONTROLLER_FIRMWARE_INFO & item)
{
    INFINEON_FIRMWARE_FOOTER footer;
    item.tailSize = sizeof(footer);
    (void)ByteReader(firmware).read((UINT64)firmware.size() - sizeof(footer), footer);
    const UString vendor = infineonVendor(firmware, sizeof(UINT32));
    item.subtype = Subtypes::UsbcControllerFirmware;
    item.name = UString("Infineon USB-C controller firmware");
    item.info = UString("Vendor: ") + vendor + UString("\n") + infineonFooterInfo(footer);
}

static void describeInfineonFlash(const UByteArray & firmware, CONTROLLER_FIRMWARE_INFO & item)
{
    InfineonFlash flash;
    (void)infineonFlash(ByteReader(firmware), 0, flash);
    const UString vendor = infineonVendor(firmware, flash.second.Start);
    item.subtype = Subtypes::UsbcControllerFirmware;
    item.name = UString("Infineon USB-C controller flash");
    item.info = UString("Vendor: ") + vendor + UString("\n");
    item.tailSize = INFINEON_FLASH_SECOND_FOOTER;

    const CONTROLLER_FIRMWARE_PART bootCode = { 0, flash.first.Start, UString("Boot code"), UString(), UString() };
    item.parts.push_back(bootCode);
    const INFINEON_FIRMWARE_FOOTER* const footers[] = { &flash.first, &flash.second };
    for (size_t i = 0; i < 2; i++) {
        const UString partVendor = infineonVendor(firmware, footers[i]->Start);
        const CONTROLLER_FIRMWARE_PART part = {
            footers[i]->Start, footers[i]->Size, UString("Infineon USB-C controller firmware"), UString(),
            UString("Vendor: ") + partVendor + UString("\n") + infineonFooterInfo(*footers[i])
        };
        item.parts.push_back(part);
    }
}

static void describeTiFirmware(const UByteArray & firmware, CONTROLLER_FIRMWARE_INFO & item)
{
    TI_FIRMWARE_HEADER header;
    (void)ByteReader(firmware).read(0, header);
    item.subtype = Subtypes::UsbcControllerFirmware;
    item.name = UString("TI USB-C controller firmware");
    item.text =
        usprintf("%04X.%02X.%02X", header.Version >> 16, (header.Version >> 8) & 0xFF, header.Version & 0xFF);
    item.info = UString("Version: ")
        + item.text
        + usprintf("\nCode offset: %Xh\nCode size: %Xh (%u)\n", header.CodeOffset, header.CodeSize,
                   header.CodeSize);
}

// The vendors whose configurations are known
static UString usbVendorText(const UINT16 id)
{
    switch (id) {
        case 0x03F0: return UString(" (HP)");
        case 0x0451: return UString(" (Texas Instruments)");
        case 0x17EF: return UString(" (Lenovo)");
    }
    return UString();
}

// The main fields of the configuration in the data of a block, and whether its hash is right
static UString tiConfigurationInfo(const UByteArray & data, bool & valid)
{
    TI_CONFIGURATION configuration;
    (void)ByteReader(data).read(0, configuration);
    const std::string hash(reinterpret_cast<const char*>(configuration.Hash), sizeof(configuration.Hash));
    valid = hash == sha2Hash(byteString(data.mid(offsetof(TI_CONFIGURATION, Signature))), SHA256_HASH_SIZE);
    return usprintf("USB vendor ID: %04Xh", configuration.UsbVendorId)
        + usbVendorText(configuration.UsbVendorId)
        + usprintf("\nUSB product ID: %04Xh\nConfiguration hash: %s\n", configuration.UsbProductId,
                   valid ? "valid" : "invalid");
}

static void describeTiConfig(const UByteArray & firmware, CONTROLLER_FIRMWARE_INFO & item)
{
    const UINT32 blockSize = (UINT32)firmware.size() - SHA256_HASH_SIZE;
    const UINT32 dataOffset = offsetof(TI_CONFIGURATION_HEADER, Configuration);
    const bool blockValid =
        byteString(firmware.mid(blockSize)) == sha2Hash(byteString(firmware.left(blockSize)), SHA256_HASH_SIZE);
    bool valid = false;
    item.subtype = Subtypes::UsbcControllerFirmware;
    item.name = UString("TI USB-C controller configuration");
    item.info = tiConfigurationInfo(firmware.mid(dataOffset, blockSize - dataOffset), valid)
        + usprintf("Block hash: %s\n", blockValid ? "valid" : "invalid");
    if (!valid || !blockValid)
        item.errors.push_back(
            MessageText(ControllerMessages::TiConfigurationHashInvalid, UString("hash is invalid")));
}

static void describeTiBlocks(const UByteArray & firmware, CONTROLLER_FIRMWARE_INFO & item)
{
    const ByteReader reader(firmware);
    std::vector<UINT32> blocks;
    UINT64 end = 0;
    (void)tiBlocks(reader, 0, blocks, end);
    TI_BLOCKS_HEADER header;
    (void)reader.read(0, header);
    const std::string headerData = byteString(firmware.mid(sizeof(header), blocks[0] - (UINT32)sizeof(header)));
    const std::string hash(reinterpret_cast<const char*>(header.Hash), sizeof(header.Hash));
    const bool headerValid = hash == sha2Hash(headerData, SHA256_HASH_SIZE);
    item.subtype = Subtypes::UsbcControllerFirmware;
    item.name = UString("TI USB-C controller firmware");
    item.info = usprintf("Number of data blocks: %u\nHeader hash: %s\n", header.Block.Number,
                         headerValid ? "valid" : "invalid");
    if (!headerValid)
        item.errors.push_back(
            MessageText(ControllerMessages::TiHeaderHashInvalid, UString("header hash is invalid")));

    // The last block is the configuration, and its hash covers it up to its end
    const UINT32 configurationOffset = blocks.back() + (UINT32)sizeof(TI_BLOCK_HEADER);
    const UByteArray configuration = firmware.mid(configurationOffset, (UINT32)end - configurationOffset);
    bool configurationValid = false;
    item.info += tiConfigurationInfo(configuration, configurationValid);
    if (!configurationValid)
        item.errors.push_back(MessageText(ControllerMessages::TiConfigurationBlockHashInvalid,
                                          UString("configuration hash is invalid")));
    // A hash of the whole firmware belongs to it only if it is right
    if (end < (UINT64)firmware.size())
        item.info += UString("Firmware hash: valid\n");
}

static UINT64 amdImcSize(const ByteReader & reader, const UINT32 offset)
{
    std::vector<char> marker;
    if (!reader.readArray((UINT64)offset + AMD_IMC_MARKER_OFFSET, sizeof(AMD_IMC_MARKER) - 1, marker)
        || std::string(marker.begin(), marker.end()) != AMD_IMC_MARKER)
        return 0;
    return AMD_IMC_SIZE;
}

static void describeAmdImc(const UByteArray & firmware, CONTROLLER_FIRMWARE_INFO & item)
{
    item.subtype = Subtypes::EmbeddedControllerFirmware;
    item.name = UString("AMD IMC firmware");
    const std::string text(firmware.constData() + AMD_IMC_TEXT_OFFSET, 0x40);
    std::istringstream words(text.substr(0, text.find('\0')));
    std::string chip, date, label, revision;
    if (words >> chip >> date >> label >> revision && label == "Revision:") {
        item.text = UString((chip + " " + revision).c_str());
        item.info = UString(("Chip: " + chip + "\nDate: " + date + "\nRevision: " + revision + "\n").c_str());
    }
    const bool valid = (UINT8)sumOfBytes(firmware, 0, (UINT32)firmware.size()) == 0;
    item.info += usprintf("Checksum: %s\n", valid ? "valid" : "invalid");
    if (!valid)
        item.errors.push_back(
            MessageText(ControllerMessages::AmdImcChecksumInvalid, UString("checksum is invalid")));
}

static UINT64 amdXhciSize(const ByteReader & reader, const UINT32 offset)
{
    AMD_XHCI_HEADER header;
    UINT32 signature = 0;
    UINT16 signature2 = 0;
    if (!reader.read(offset, header)
        || header.Magic != AMD_XHCI_HEADER_MAGIC
        || (header.SignatureOffset != AMD_XHCI_OFFSET && header.SignatureOffset != AMD_XHCI_OFFSET2)
        || !reader.read((UINT64)offset + header.SignatureOffset, signature)
        || !reader.read((UINT64)offset + header.SignatureOffset + sizeof(signature), signature2)
        || signature != AMD_XHCI_SIGNATURE
        || signature2 != AMD_XHCI_SIGNATURE2)
        return 0;
    return (UINT64)0x10 + header.SignatureOffset + header.CodeSize;
}

// The same with the other part in front
static UINT64 amdXhciPartsSize(const ByteReader & reader, const UINT32 offset)
{
    UINT32 signature = 0;
    if (!reader.read(offset, signature)
        || signature != AMD_XHCI_FIRST_PART
        || !reader.fits(offset, AMD_XHCI_FIRST_PART_SIZE))
        return 0;
    const UINT64 size = amdXhciSize(reader, offset + AMD_XHCI_FIRST_PART_SIZE);
    return size == 0 ? 0 : AMD_XHCI_FIRST_PART_SIZE + size;
}

static void describeAmdXhci(const UByteArray & firmware, CONTROLLER_FIRMWARE_INFO & item)
{
    const ByteReader reader(firmware);
    const bool parts = amdXhciPartsSize(reader, 0) != 0;
    AMD_XHCI_HEADER header;
    (void)reader.read(parts ? AMD_XHCI_FIRST_PART_SIZE : 0, header);
    item.subtype = Subtypes::UsbControllerFirmware;
    item.name = UString("AMD xHCI firmware");
    item.info =
        usprintf("Number of parts: %u\nCode size: %Xh (%u)\n", parts ? 2 : 1, header.CodeSize, header.CodeSize);
}

static UINT64 amdPromontorySize(const ByteReader & reader, const UINT32 offset)
{
    AMD_PROMONTORY_HEADER header;
    if (!reader.read(offset, header)
        || (header.Size != AMD_PROMONTORY_SIZE && header.Size != AMD_PROMONTORY_SIZE2)
        || std::string(header.ChipSuffix, sizeof(header.ChipSuffix)) != "_FW")
        return 0;
    for (size_t i = 0; i < sizeof(header.Chip); i++) {
        if (header.Chip[i] <= ' ' || header.Chip[i] > '~')
            return 0;
    }
    return header.Size;
}

static void describeAmdPromontory(const UByteArray & firmware, CONTROLLER_FIRMWARE_INFO & item)
{
    AMD_PROMONTORY_HEADER header;
    (void)ByteReader(firmware).read(0, header);
    item.subtype = Subtypes::ChipsetControllerFirmware;
    item.name = UString("AMD Promontory firmware");
    item.text = UString(std::string(header.Chip, sizeof(header.Chip)).c_str());
    item.info = UString("Chip: ") + item.text + UString("\n");
    if (isBcd(header.Date[0], 0x00, 0x99)
        && isBcd(header.Date[1], 0x01, 0x12)
        && isBcd(header.Date[2], 0x01, 0x31))
        item.info += usprintf("Date: %02X.%02X.20%02X\n", header.Date[2], header.Date[1], header.Date[0]);
    const UINT32 codeSize =
        header.Size == AMD_PROMONTORY_SIZE ? AMD_PROMONTORY_CODE_SIZE : AMD_PROMONTORY_CODE_SIZE2;
    const bool valid = sumOfBytes(firmware, offsetof(AMD_PROMONTORY_HEADER, Unknown), codeSize) == header.Checksum;
    item.info += usprintf("Checksum: %08Xh, %s\n", header.Checksum, valid ? "valid" : "invalid");
    if (!valid)
        item.errors.push_back(
            MessageText(ControllerMessages::AmdPromontoryChecksumInvalid, UString("checksum is invalid")));
}

// A text in a field of fixed size, up to the zero byte that ends it
static std::string fieldText(const char* field, const size_t size)
{
    std::string text;
    for (size_t i = 0; i < size && field[i] >= ' ' && field[i] <= '~'; i++)
        text += field[i];
    return text;
}

static UINT64 paradeSize(const ByteReader & reader, const UINT32 offset)
{
    const std::string start(PARADE_CODE_START);
    std::vector<char> code;
    PARADE_TEXTS texts;
    if (!reader.readArray(offset, start.size(), code)
        || std::string(code.begin(), code.end()) != start
        || !reader.read((UINT64)offset + PARADE_TEXT_OFFSET, texts)
        || std::string(texts.Project, 2) != "PS")
        return 0;
    return PARADE_FIRMWARE_SIZE;
}

static void describeParade(const UByteArray & firmware, CONTROLLER_FIRMWARE_INFO & item)
{
    PARADE_TEXTS texts;
    (void)ByteReader(firmware).read(PARADE_TEXT_OFFSET, texts);
    const std::string project = fieldText(texts.Project, sizeof(texts.Project));
    const std::string chip = project.substr(0, project.find(' '));
    item.subtype = Subtypes::UsbcControllerFirmware;
    item.name = UString("Parade USB4 retimer firmware");
    item.text = UString(chip.c_str());
    item.info = UString(("Chip: "
                         + chip
                         + "\nCustomer: "
                         + fieldText(texts.Customer, sizeof(texts.Customer))
                         + "\nLoader: "
                         + fieldText(texts.Loader, sizeof(texts.Loader))
                         + "\nProject: "
                         + project
                         + "\n")
                            .c_str());
}

// A CRC32 without its last inversion and with the bits in reverse order
static UINT32 nuvotonChecksum(const UByteArray & data, const UINT32 offset, const UINT32 size)
{
    const UINT32 crc = ~(UINT32)crc32(0, reinterpret_cast<const Bytef*>(data.constData() + offset), size);
    UINT32 reversed = 0;
    for (UINT32 i = 0; i < 32; i++)
        reversed |= ((crc >> i) & 1) << (31 - i);
    return reversed;
}

static UINT32 nuvotonHeaderSize(const ByteReader & reader, const UINT64 offset)
{
    NUVOTON_HEADER header;
    NUVOTON_HEADER2 header2;
    if (reader.read(offset, header)
        && (header.Type == NUVOTON_TYPE_CHECKED || header.Type == NUVOTON_TYPE_UNCHECKED))
        return sizeof(header);
    if (!reader.read(offset, header2))
        return 0;
    return header2.Version == NUVOTON_VERSION_SMALL ? NUVOTON_HEADER_SIZE_SMALL
        : header2.Version == NUVOTON_VERSION_LARGE  ? NUVOTON_HEADER_SIZE_LARGE
                                                    : 0;
}

static UINT64 nuvotonSize(const ByteReader & reader, const UINT32 offset)
{
    const UINT32 headerSize = nuvotonHeaderSize(reader, offset);
    NUVOTON_HEADER header;
    NUVOTON_HEADER2 header2;
    if (headerSize == 0 || !reader.read(offset, header) || !reader.read(offset, header2))
        return 0;
    if (headerSize == sizeof(header) && header.Type == NUVOTON_TYPE_CHECKED) {
        std::vector<char> bytes;
        (void)reader.readArray(offset, offsetof(NUVOTON_HEADER, HeaderChecksum), bytes);
        if (nuvotonChecksum(UByteArray(bytes.data(), (int)bytes.size()), 0, (UINT32)bytes.size())
            != header.HeaderChecksum)
            return 0;
    }
    const UINT32 codeSize = headerSize == sizeof(header) ? header.CodeSize : header2.CodeSize;
    return codeSize < NUVOTON_MIN_CODE_SIZE ? 0 : (UINT64)headerSize + codeSize;
}

static void describeNuvoton(const UByteArray & firmware, CONTROLLER_FIRMWARE_INFO & item)
{
    const ByteReader reader(firmware);
    item.subtype = Subtypes::EmbeddedControllerFirmware;
    item.name = UString("Nuvoton controller firmware");
    item.headerSize = nuvotonHeaderSize(reader, 0);
    if (item.headerSize != sizeof(NUVOTON_HEADER)) {
        NUVOTON_HEADER2 header;
        (void)reader.read(0, header);
        item.info = usprintf("Load address: %08Xh\nEntry point: %08Xh\nFirmware size: %Xh (%u)\n",
                             header.LoadAddress, header.EntryPoint, header.CodeSize, header.CodeSize);
        return;
    }

    NUVOTON_HEADER header;
    (void)reader.read(0, header);
    describeControllerCode(firmware.mid(item.headerSize), item);
    item.info += usprintf("Load address: %08Xh\nEntry point: %08Xh\nFirmware size: %Xh (%u)\n", header.LoadAddress,
                          header.EntryPoint, header.CodeSize, header.CodeSize);
    CHROME_EC_VERSION version;
    if (reader.read(sizeof(header) + CHROME_EC_VERSION_OFFSET, version)
        && version.Signature == CHROME_EC_VERSION_SIGNATURE
        && version.Signature2 == CHROME_EC_VERSION_SIGNATURE2) {
        const UString text(fieldText(version.Version, sizeof(version.Version)).c_str());
        item.text += UString(item.text.isEmpty() ? "" : ", ") + text;
        item.info += UString("Version: ") + text + UString("\n");
    }
    if (header.Type != NUVOTON_TYPE_CHECKED)
        return;
    const UINT64 checkedEnd = (UINT64)sizeof(header) + header.CheckedEnd + 1;
    const bool valid = header.CheckedStart <= header.CheckedEnd
        && checkedEnd <= (UINT64)firmware.size()
        && nuvotonChecksum(firmware, (UINT32)sizeof(header) + header.CheckedStart,
                           header.CheckedEnd - header.CheckedStart + 1)
            == header.CodeChecksum;
    item.info += usprintf("Header checksum: valid\nFirmware checksum: %s\n", valid ? "valid" : "invalid");
    if (!valid)
        item.errors.push_back(
            MessageText(ControllerMessages::NuvotonChecksumInvalid, UString("checksum is invalid")));
}

// The size of what follows the data of a part
static UINT32 asusControllerTailSize(const UINT32 signature)
{
    return signature == ASUS_CONTROLLER_SIGNED  ? (UINT32)sizeof(ASUS_CONTROLLER_TRAILER)
        : signature == ASUS_CONTROLLER_CHECKSUM ? (UINT32)sizeof(UINT32)
                                                : SHA256_HASH_SIZE;
}

// Checks an RSASSA-PSS signature with a SHA256 hash, everything big-endian
static bool pssSignatureValid(const std::string & modulus, const UINT32 exponent, const std::string & signature,
                              const UByteArray & data)
{
    return rsa_check_signature(reinterpret_cast<const UINT8*>(modulus.data()), (UINT32)modulus.size(), exponent,
                               reinterpret_cast<const UINT8*>(signature.data()), (UINT32)signature.size(),
                               TCG_SIGNATURE_SCHEME_ID_RSAPSS, TCG_HASH_ALGORITHM_ID_SHA256,
                               reinterpret_cast<const UINT8*>(data.constData()), (UINT32)data.size())
        == RSA_SIGNATURE_VALID;
}

static UINT64 asusControllerSize(const ByteReader & reader, const UINT32 offset)
{
    ASUS_CONTROLLER_HEADER header;
    if (!reader.read(offset, header)
        || header.HeaderSize != sizeof(header)
        || header.Zero != 0
        || (header.LoadAddress & 0xFFF00000) != ASUS_CONTROLLER_LOAD_ADDRESS
        || header.DataSize < ASUS_CONTROLLER_MIN_SIZE
        || header.DataSize > ASUS_CONTROLLER_MAX_SIZE)
        return 0;
    const UINT64 dataEnd = sizeof(header) + (UINT64)header.DataSize;
    if (header.Signature == ASUS_CONTROLLER_SIGNED) {
        ASUS_CONTROLLER_TRAILER trailer;
        if (!reader.read(offset + dataEnd, trailer)
            || trailer.Signature != ASUS_CONTROLLER_TRAILER_SIGNATURE
            || trailer.Size != sizeof(trailer)
            || trailer.HashType != ASUS_CONTROLLER_TRAILER_HASH
            || trailer.KeyType != ASUS_CONTROLLER_TRAILER_KEY
            || trailer.SignatureType != ASUS_CONTROLLER_TRAILER_SIGNED)
            return 0;
    }
    return dataEnd + asusControllerTailSize(header.Signature);
}

static void describeAsusController(const UByteArray & firmware, CONTROLLER_FIRMWARE_INFO & item)
{
    const ByteReader reader(firmware);
    ASUS_CONTROLLER_HEADER header;
    (void)reader.read(0, header);
    item.subtype = Subtypes::UnknownControllerFirmware;
    item.name = UString("ASUS controller firmware");
    item.text = UString(fieldText(firmware.constData(), sizeof(header.Signature)).c_str());
    item.headerSize = sizeof(header);
    item.tailSize = asusControllerTailSize(header.Signature);
    item.info = UString("Part: ")
        + item.text
        + usprintf("\nLoad address: %08Xh\nData size: %Xh (%u)\nFlags: %08Xh\n", header.LoadAddress,
                   header.DataSize, header.DataSize, header.Flags);
    if (header.VersionBuild != UINT32_MAX)
        item.info += usprintf("Version: %u.%u.%u.%u\n", header.VersionMajor, header.VersionMinor,
                              header.VersionRevision, header.VersionBuild);

    const UINT32 dataEnd = (UINT32)firmware.size() - item.tailSize;
    const UByteArray signedData = firmware.left(dataEnd);
    if (header.Signature == ASUS_CONTROLLER_CHECKSUM) {
        UINT32 checksum = 0;
        (void)reader.read(dataEnd, checksum);
        const Bytef* data = reinterpret_cast<const Bytef*>(firmware.constData() + sizeof(header));
        const bool valid = (UINT32)crc32(0, data, header.DataSize) == checksum;
        item.info += usprintf("Checksum: %08Xh, %s\n", checksum, valid ? "valid" : "invalid");
        if (!valid)
            item.errors.push_back(
                MessageText(ControllerMessages::AsusChecksumInvalid, UString("checksum is invalid")));
        return;
    }

    const bool isSigned = header.Signature == ASUS_CONTROLLER_SIGNED;
    const UINT32 hashOffset = dataEnd + (isSigned ? (UINT32)offsetof(ASUS_CONTROLLER_TRAILER, Hash) : 0);
    const bool hashValid = byteString(firmware.mid(hashOffset, SHA256_HASH_SIZE))
        == sha2Hash(byteString(signedData), SHA256_HASH_SIZE);
    item.checks = usprintf("Hash: %s\n", hashValid ? "valid" : "invalid");
    if (!hashValid)
        item.errors.push_back(MessageText(ControllerMessages::AsusHashInvalid, UString("hash is invalid")));
    if (!isSigned)
        return;
    ASUS_CONTROLLER_TRAILER trailer;
    (void)reader.read(dataEnd, trailer);
    const UINT32 exponent =
        ((UINT32)trailer.Exponent[0] << 16) | ((UINT32)trailer.Exponent[1] << 8) | trailer.Exponent[2];
    const std::string modulus(reinterpret_cast<const char*>(trailer.Modulus), sizeof(trailer.Modulus));
    const std::string signature(reinterpret_cast<const char*>(trailer.SignatureBytes),
                                sizeof(trailer.SignatureBytes));
    const bool valid = pssSignatureValid(modulus, exponent, signature, signedData);
    item.keys = UString("RSA public key:")
        + hexBytes(modulus)
        + UString("\nRSA signature:")
        + hexBytes(signature)
        + UString("\n");
    item.checks += usprintf("Signature: %s\n", valid ? "valid" : "invalid");
    if (!valid)
        item.errors.push_back(
            MessageText(ControllerMessages::AsusSignatureInvalid, UString("signature is invalid")));
}

static UINT64 huaweiAreaSize(const ByteReader & reader, const UINT32 offset)
{
    HUAWEI_AREA_TABLE table;
    return reader.read(offset, table)
            && memcmp(table.Signature, HUAWEI_AREA_SIGNATURE2, sizeof(table.Signature)) == 0
        ? HUAWEI_AREA_SIZE
        : 0;
}

static void describeHuaweiArea(const UByteArray & firmware, CONTROLLER_FIRMWARE_INFO & item)
{
    HUAWEI_AREA_TABLE table;
    (void)ByteReader(firmware).read(0, table);
    const std::string hash(reinterpret_cast<const char*>(table.Hash), sizeof(table.Hash));
    const bool valid =
        hash == sha2Hash(byteString(firmware.left(offsetof(HUAWEI_AREA_TABLE, Hash))), SHA256_HASH_SIZE);
    item.subtype = Subtypes::EmbeddedControllerFirmware;
    item.name = UString("Huawei controller area table");
    item.headerSize = sizeof(table);
    item.info =
        usprintf("Distance between copies: %Xh\nHash: %s\n", table.CopyDistance, valid ? "valid" : "invalid");
    if (!valid)
        item.errors.push_back(MessageText(ControllerMessages::HuaweiAreaHashInvalid, UString("hash is invalid")));
}

static UINT64 huaweiFirmwareSize(const ByteReader & reader, const UINT32 offset)
{
    HUAWEI_FIRMWARE_HEADER header;
    if (!reader.read(offset, header)
        || memcmp(header.Signature, HUAWEI_IMAGE_SIGNATURE2, sizeof(header.Signature)) != 0
        || header.Size < HUAWEI_FIRMWARE_MIN_SIZE
        || header.Size > HUAWEI_FIRMWARE_MAX_SIZE)
        return 0;
    return (UINT64)offsetof(HUAWEI_FIRMWARE_HEADER, FirmwareCheck) + header.Size;
}

static UINT32 bigEndian32(const UINT8* bytes)
{
    return ((UINT32)bytes[0] << 24) | ((UINT32)bytes[1] << 16) | ((UINT32)bytes[2] << 8) | bytes[3];
}

static void describeHuaweiFirmware(const UByteArray & firmware, CONTROLLER_FIRMWARE_INFO & item)
{
    HUAWEI_FIRMWARE_HEADER header;
    (void)ByteReader(firmware).read(0, header);
    item.subtype = Subtypes::EmbeddedControllerFirmware;
    item.name = UString("Huawei controller firmware");
    item.headerSize = sizeof(header);
    const UINT32 codeSize = (UINT32)firmware.size() - (UINT32)sizeof(header);
    describeControllerCode(firmware.mid(sizeof(header)), item);
    item.info += usprintf("Firmware size: %Xh (%u)\n", codeSize, codeSize);

    const UINT32 headerOffset = offsetof(HUAWEI_FIRMWARE_HEADER, Unknown);
    const struct {
        const char* name;
        const char* keyName;
        const UINT8* check;
        const UINT8* key;
        UINT32 exponent;
        UByteArray data;
    } checks[] = {
        { "Firmware", "firmware", header.FirmwareCheck, header.FirmwareKey, bigEndian32(header.FirmwareExponent),
          firmware.mid(offsetof(HUAWEI_FIRMWARE_HEADER, HeaderCheck)) },
        { "Header", "header", header.HeaderCheck, header.HeaderKey, bigEndian32(header.HeaderExponent),
          firmware.mid(headerOffset, sizeof(header) - headerOffset) },
    };
    for (size_t i = 0; i < 2; i++) {
        bool valid = false;
        const bool hasKey = checks[i].exponent != 0;
        const std::string check(reinterpret_cast<const char*>(checks[i].check),
                                hasKey ? sizeof(header.FirmwareKey) : SHA256_HASH_SIZE);
        if (hasKey) {
            const std::string key(reinterpret_cast<const char*>(checks[i].key), sizeof(header.FirmwareKey));
            valid = pssSignatureValid(key, checks[i].exponent, check, checks[i].data);
            item.keys += usprintf("RSA public key of the %s:", checks[i].keyName)
                + hexBytes(key)
                + usprintf("\nRSA signature of the %s:", checks[i].keyName)
                + hexBytes(check)
                + UString("\n");
            item.checks += usprintf("%s signature: %s\n", checks[i].name, valid ? "valid" : "invalid");
        }
        else {
            valid = check == sha2Hash(byteString(checks[i].data), SHA256_HASH_SIZE);
            item.checks += usprintf("%s hash: %s\n", checks[i].name, valid ? "valid" : "invalid");
        }
        if (!valid && hasKey)
            item.errors.push_back(
                MessageText(ControllerMessages::HuaweiSignatureInvalid, UString("signature is invalid")));
        else if (!valid)
            item.errors.push_back(MessageText(ControllerMessages::HuaweiHashInvalid, UString("hash is invalid")));
    }
}

// A layout of controller firmware: the value the raw area search finds it by and where in the firmware that
// stands, how the size is found, and what the item shows. HP's layouts have a parser of their own, which adds
// items below them
struct ControllerFirmwareLayout {
    UINT32 value;
    UINT32 mask;
    UINT32 valueOffset;
    UINT64 (*size)(const ByteReader & reader, const UINT32 offset);
    void (*describe)(const UByteArray & firmware, CONTROLLER_FIRMWARE_INFO & item);
};

// clang-format off
static const ControllerFirmwareLayout controllerFirmwareLayouts[] = {
    { HP_CONTROLLER_SIGNATURE,        0xFFFFFFFF, 0,                  hpSize,             NULL },
    { HP_CONTROLLER_PARTS_SIGNATURE,  0xFFFFFFFF, 0,                  hpPartsSize,        NULL },
    { SMSC_CONTROLLER_SIGNATURE,      0xFFFFFFFF, 0,                  smscSize,           describeSmsc },
    { SMSC_KEYBOARD_LOADER,           0xFFFFFFFF, 4,                  smscKeyboardSize,   describeSmscKeyboard },
    { SMSC_KEYBOARD_LOADER2,          0xFFFFFFFF, 4,                  smscKeyboardSize,   describeSmscKeyboard },
    { SMSC_KEYBOARD_MAIN,             0xFFFFFFFF, 4,                  smscKeyboardSize,   describeSmscKeyboard },
    { SMSC_KEYBOARD_SAMSUNG,          0xFFFFFFFF, 4,                  smscKeyboardSize,   describeSmscKeyboard },
    { MICROCHIP_CONTROLLER_SIGNATURE, 0xFFFFFFFF, 0,                  microchipSize,      describeMicrochip },
    { ITE_MARKER_SIGNATURE,           0xFFFFFFFF, ITE_MARKER_OFFSET,  iteSize,            describeIte },
    { ITE_MARKER_SIGNATURE,           0xFFFFFFFF, ITE_MARKER_OFFSET2, iteSize,            describeIte },
    { ENE_HEADER_SIGNATURE,           0xFFFFFFFF, ENE_HEADER_OFFSET,  eneSize,            describeEne },
    { KEYBOARD_CONTROLLER_SIGNATURE,  0xFFFFFFFF, 0,                  keyboardSize,       describeKeyboard },
    { KEYBOARD_CONTROLLER_SIGNATURE2, 0x00FFFFFF, 0,                  keyboardSize,       describeKeyboard },
    { INSYDE_KEYBOARD_SIGNATURE,      0xFFFFFFFF, 0,                  insydeKeyboardSize, describeInsyde },
    { CYPRESS_ROW_START,              0x00FFFFFF, 6,                  cypressSize,        describeCypress },
    { INFINEON_FIRMWARE_SIGNATURE,    0xFFFFFFFF, 0x1800,             infineonFlashSize,  describeInfineonFlash },
    { INFINEON_FIRMWARE_SIGNATURE,    0xFFFFFFFF, 0x200,              infineonFlashSize,  describeInfineonFlash },
    { INFINEON_FIRMWARE_SIGNATURE,    0xFFFFFFFF, 4,                  infineonSize,       describeInfineon },
    { TI_FIRMWARE_SIGNATURE,          0xFFFFFFFF, 0,                  tiFirmwareSize,     describeTiFirmware },
    { TI_BLOCKS_SIGNATURE,            0xFFFFFFFF, 0,                  tiBlocksSize,       describeTiBlocks },
    { TI_CONFIGURATION_SIGNATURE,     0xFFFFFFFF, 0,                  tiConfigSize,       describeTiConfig },
    { AMD_IMC_SIGNATURE,              0xFFFFFFFF, AMD_IMC_MARKER_OFFSET, amdImcSize,      describeAmdImc },
    { AMD_XHCI_SIGNATURE,             0xFFFFFFFF, AMD_XHCI_PARTS_OFFSET,  amdXhciPartsSize, describeAmdXhci },
    { AMD_XHCI_SIGNATURE,             0xFFFFFFFF, AMD_XHCI_PARTS_OFFSET2, amdXhciPartsSize, describeAmdXhci },
    { AMD_XHCI_SIGNATURE,             0xFFFFFFFF, AMD_XHCI_OFFSET,    amdXhciSize,        describeAmdXhci },
    { AMD_XHCI_SIGNATURE,             0xFFFFFFFF, AMD_XHCI_OFFSET2,   amdXhciSize,        describeAmdXhci },
    { AMD_PROMONTORY_SIGNATURE,       0xFFFFFFFF, 0,                  amdPromontorySize,  describeAmdPromontory },
    { PARADE_TEXT_SIGNATURE,          0xFFFFFFFF, PARADE_TEXT_OFFSET, paradeSize,         describeParade },
    { NUVOTON_SIGNATURE,              0xFFFFFFFF, 0,                  nuvotonSize,        describeNuvoton },
    { ASUS_CONTROLLER_SIGNED,         0xFFFFFFFF, 0,                  asusControllerSize, describeAsusController },
    { ASUS_CONTROLLER_CHECKSUM,       0xFFFFFFFF, 0,                  asusControllerSize, describeAsusController },
    { ASUS_CONTROLLER_HASHED,         0xFFFFFFFF, 0,                  asusControllerSize, describeAsusController },
    { HUAWEI_AREA_SIGNATURE,          0xFFFFFFFF, 0,                  huaweiAreaSize,     describeHuaweiArea },
    { HUAWEI_IMAGE_SIGNATURE,         0xFFFFFFFF, 0,                  huaweiFirmwareSize, describeHuaweiFirmware },
};
// clang-format on

// The layout of the firmware that starts at the offset and has the value in the place it is found by, or NULL
static const ControllerFirmwareLayout* controllerFirmwareLayout(const ByteReader & reader,
                                                                const UINT32 searchStart, const UINT32 valueOffset,
                                                                const UINT32 value, UINT64 & size)
{
    for (size_t i = 0; i < sizeof(controllerFirmwareLayouts) / sizeof(controllerFirmwareLayouts[0]); i++) {
        const ControllerFirmwareLayout & layout = controllerFirmwareLayouts[i];
        if ((value & layout.mask) != layout.value || valueOffset < (UINT64)searchStart + layout.valueOffset)
            continue;
        size = layout.size(reader, valueOffset - layout.valueOffset);
        if (size == OPEN_END || (size != 0 && reader.fits(valueOffset - layout.valueOffset, size)))
            return &layout;
    }
    return NULL;
}

bool findControllerFirmware(const UByteArray & data, const UINT32 searchStart, const UINT32 offset,
                            const UINT32 value, CONTROLLER_FIRMWARE_PLACE & place)
{
    UINT64 size = 0;
    const ControllerFirmwareLayout* layout =
        controllerFirmwareLayout(ByteReader(data), searchStart, offset, value, size);
    if (!layout)
        return false;
    place.offset = offset - layout->valueOffset;
    place.size = size == OPEN_END ? 0 : (UINT32)size;
    return true;
}

UINT32 controllerFirmwareOpenSize(const UByteArray & data, const UINT32 offset, const UINT32 end)
{
    // The controller reads whole banks, so the firmware ends in front of the first blank one
    for (UINT64 bank = offset; bank < end; bank += ITE_BANK_SIZE) {
        if (isBlank(data, bank, std::min((UINT64)ITE_BANK_SIZE, end - bank)))
            return (UINT32)(bank - offset);
    }
    return end - offset;
}

// Keeps a public key that the checks of signed ranges may need, once for all copies of the firmware
void FfsParser::addControllerKey(const std::string & key, const UModelIndex & index)
{
    for (size_t i = 0; i < controllerKeys.size(); i++) {
        if (controllerKeys[i].first == key)
            return;
    }
    if (controllerKeys.size() < MAX_CONTROLLER_PUBLIC_KEYS)
        controllerKeys.push_back(std::make_pair(key, index));
}

// MSI's signature of ENE controller firmware needs the key from a file, which can stand behind the firmware
void FfsParser::checkEneSignatures()
{
    std::vector<std::string> keys;
    if (!signedEneControllers.empty()) {
        for (int file = openedImage.indexOf(MSI_FW_CAPSULE_HEADER_FILE_GUID);
             file >= 0 && keys.size() < MAX_CONTROLLER_PUBLIC_KEYS;
             file = openedImage.indexOf(MSI_FW_CAPSULE_HEADER_FILE_GUID, file + 1)) {
            const UByteArray key = openedImage.mid(file + MSI_ENE_KEY_OFFSET, MSI_ENE_SIGNATURE_SIZE);
            if (key.size() == MSI_ENE_SIGNATURE_SIZE)
                keys.push_back(std::string(key.constData(), key.size()));
        }
    }
    for (size_t i = 0; i < signedEneControllers.size(); i++) {
        const UModelIndex & index = signedEneControllers[i];
        const UByteArray tail = model->tail(index);
        const std::string signature(tail.constData(), tail.size());
        const std::string littleEndian(signature.rbegin(), signature.rend());
        const UByteArray data = model->body(index).left(MSI_ENE_SIGNED_SIZE);
        std::string key;
        for (size_t j = 0; key.empty() && j < keys.size(); j++) {
            if (controllerSignatureValid(std::string(keys[j].rbegin(), keys[j].rend()), littleEndian, data))
                key = keys[j];
        }
        const bool valid = !key.empty();
        const UString check = keys.empty() ? UString("Signature: not verified, the image doesn't hold the key")
                                           : UString("Signature: ") + UString(valid ? "valid" : "invalid");
        model->addInfoLine(index, check);
        securityInfo += model->name(index) + usprintf(" found at base %Xh\n", model->base(index));
        if (!keys.empty())
            securityInfo +=
                UString("RSA public key:") + hexBytes(valid ? key : keys.front(), true) + UString("\n");
        securityInfo +=
            UString("RSA signature:") + hexBytes(signature, true) + UString("\n") + check + UString("\n\n");
        if (!keys.empty() && !valid)
            msgError(ControllerMessages::EneSignatureInvalid,
                     model->name(index) + UString(" signature is invalid"), index);
    }
}

// The layout of the firmware at the offset itself, which the raw area search knows only by the value inside
static const ControllerFirmwareLayout* layoutOfFirmwareAt(const ByteReader & reader, const UINT32 offset,
                                                          UINT64 & size)
{
    for (size_t i = 0; i < sizeof(controllerFirmwareLayouts) / sizeof(controllerFirmwareLayouts[0]); i++) {
        const UINT64 valueOffset = (UINT64)offset + controllerFirmwareLayouts[i].valueOffset;
        UINT32 value = 0;
        if (!reader.read(valueOffset, value))
            continue;
        const ControllerFirmwareLayout* layout =
            controllerFirmwareLayout(reader, offset, (UINT32)valueOffset, value, size);
        if (layout)
            return layout;
    }
    return NULL;
}

// A part can hold firmware and configurations of the other controllers on the board, one behind the other
void FfsParser::parseHpControllerPart(const UByteArray & data, const UModelIndex & part)
{
    const ByteReader reader(data);
    const UINT32 headerSize = sizeof(HP_CONTROLLER_PART_HEADER);
    UINT32 offset = 0;
    UINT64 size = 0;
    for (const ControllerFirmwareLayout* layout = layoutOfFirmwareAt(reader, offset, size);
         layout && layout->describe && size != OPEN_END; layout = layoutOfFirmwareAt(reader, offset, size)) {
        if (parseControllerFirmware(data.mid(offset, (UINT32)size), headerSize + offset, part) != U_SUCCESS)
            break;
        offset += (UINT32)size;
    }
    if (offset != 0 && offset < (UINT32)data.size())
        addPadding(model, headerSize + offset, data.mid(offset), part);
}

USTATUS FfsParser::parseControllerFirmware(const UByteArray & firmware, const UINT32 localOffset,
                                           const UModelIndex & parent)
{
    UINT64 size = 0;
    const ControllerFirmwareLayout* layout = layoutOfFirmwareAt(ByteReader(firmware), 0, size);
    if (!layout)
        return U_INVALID_PARAMETER;
    if (!layout->describe)
        return parseHpControllerFirmware(firmware, localOffset, parent);

    CONTROLLER_FIRMWARE_INFO item;
    layout->describe(firmware, item);
    const ItemFixedState fixed = fixedStateInRawArea(model, parent);
    const UINT32 bodySize = (UINT32)firmware.size() - item.headerSize - item.tailSize;
    const UModelIndex index = model->addItem(localOffset, Types::ControllerFirmware, item.subtype, item.name,
                                             item.text, item.info + item.checks, firmware.left(item.headerSize),
                                             firmware.mid(item.headerSize, bodySize),
                                             firmware.mid(item.headerSize + bodySize), fixed, parent);
    UINT32 partsEnd = 0;
    for (size_t i = 0; i < item.parts.size(); i++) {
        const CONTROLLER_FIRMWARE_PART & part = item.parts[i];
        if (part.offset > partsEnd)
            addPadding(model, partsEnd, firmware.mid(partsEnd, part.offset - partsEnd), index);
        model->addItem(part.offset, Types::ControllerFirmware, item.subtype, part.name, part.text, part.info,
                       UByteArray(), firmware.mid(part.offset, part.size), UByteArray(), fixed, index);
        partsEnd = part.offset + part.size;
    }
    const UINT32 bodyEnd = item.headerSize + bodySize;
    if (partsEnd != 0 && partsEnd < bodyEnd)
        addPadding(model, partsEnd, firmware.mid(partsEnd, bodyEnd - partsEnd), index);
    if (!item.publicKey.empty())
        addControllerKey(item.publicKey, index);
    if (item.checkedLater)
        signedEneControllers.push_back(index);
    if (model->inImage(index))
        verifyLater(index);
    if (!item.keys.isEmpty())
        securityInfo += item.name
            + usprintf(" found at base %Xh\n", model->base(index))
            + item.info
            + item.keys
            + item.checks
            + UString("\n");
    for (size_t i = 0; i < item.errors.size(); i++)
        msgError(item.errors[i].number, item.name + UString(" ") + item.errors[i].text, index);
    return U_SUCCESS;
}

USTATUS FfsParser::parseHpControllerFirmware(const UByteArray & firmware, const UINT32 localOffset,
                                             const UModelIndex & parent)
{
    const ByteReader reader(firmware);
    const ItemFixedState fixed = fixedStateInRawArea(model, parent);
    UINT32 signature = 0;
    UINT32 type = 0;
    if (!reader.read(0, signature) || !reader.read(sizeof(signature), type))
        return U_INVALID_PARAMETER;

    if (signature == HP_CONTROLLER_PARTS_SIGNATURE) {
        const UINT32 headerSize = sizeof(HP_CONTROLLER_PARTS_HEADER);
        const UModelIndex index =
            model->addItem(localOffset, Types::ControllerFirmware, Subtypes::ControllerFirmwareParts,
                           UString("HP controller parts"), UString(), usprintf("Number of parts: %u", type),
                           firmware.left(headerSize), firmware.mid(headerSize), UByteArray(), fixed, parent);
        HP_CONTROLLER_PART_HEADER part;
        for (UINT64 offset = headerSize; reader.read(offset, part); offset = (UINT64)part.Offset + part.Size) {
            const UByteArray data = firmware.mid(part.Offset, part.Size);
            const UModelIndex partIndex =
                model->addItem((UINT32)offset, Types::ControllerFirmware, Subtypes::ControllerFirmwarePart,
                               hpControllerPartTag(part.Tag), UString(),
                               usprintf("Tag: %08Xh\nData offset: %Xh\nData size: %Xh (%u)", part.Tag, part.Offset,
                                        part.Size, part.Size),
                               firmware.mid((UINT32)offset, sizeof(part)), data, UByteArray(), fixed, index);
            parseHpControllerPart(data, partIndex);
        }
        return U_SUCCESS;
    }

    if (type == HP_CONTROLLER_TYPE_LOADER) {
        HP_CONTROLLER_LOADER_HEADER loader;
        if (!reader.read(0, loader))
            return U_INVALID_PARAMETER;
        const UString version = hpControllerLoaderVersion(firmware);
        UString info = usprintf("Type: %08Xh\n", type);
        if (!version.isEmpty())
            info += UString("Version: ") + version + UString("\n");
        info += usprintf("Load address: %08Xh\nEntry point: %08Xh\nCode size: %Xh (%u)", loader.LoadAddress,
                         loader.EntryPoint, loader.CodeSize, loader.CodeSize);
        model->addItem(localOffset, Types::ControllerFirmware, Subtypes::ControllerFirmwareLoader,
                       UString("HP controller loader"), version, info, firmware.left(sizeof(loader)),
                       firmware.mid(sizeof(loader)), UByteArray(), fixed, parent);
        return U_SUCCESS;
    }

    const HpControllerLayout* layout = hpControllerLayout(type);
    HP_CONTROLLER_LOAD_TABLE table;
    if (!layout || !reader.read(layout->tableOffset, table))
        return U_INVALID_PARAMETER;

    // Some blocks keep the parts in an otherwise erased code area, and no field names their place
    UINT32 partsOffset = 0;
    UINT32 partsSize = 0;
    for (UINT32 offset = layout->codeOffset; partsSize == 0 && reader.read(offset, signature); offset++) {
        if (signature == HP_CONTROLLER_PARTS_SIGNATURE) {
            partsOffset = offset;
            partsSize = (UINT32)hpPartsSize(reader, offset);
        }
    }

    const UByteArray code = firmware.mid(layout->codeOffset);
    const ControllerKind kind = controllerKind(code);
    const bool controller = kind.superIo || kind.embeddedController;
    const bool partsOnly = !controller && kind.chip.isEmpty() && partsSize != 0;
    const UINT8 subtype = controllerKindSubtype(
        kind, partsOnly ? (UINT8)Subtypes::ControllerFirmwareParts : (UINT8)Subtypes::UnknownControllerFirmware);
    UString text;
    UString info = usprintf("Type: %08Xh\n", type) + controllerKindInfo(kind);
    if (partsOnly)
        info += UString("Kind: Parts only\n");

    // The version is written in the way the firmware of each kind is known by
    if (table.Version != 0 && controller) {
        const UString version = usprintf(kind.superIo ? "%X.%X.%X" : "%02X.%02X.%02X", table.Version >> 16,
                                         (table.Version >> 8) & 0xFF, table.Version & 0xFF);
        text = version;
        info += UString("Version: ") + version + usprintf(" (%08Xh)\n", table.Version);
    }
    else {
        info += usprintf("Version: %08Xh\n", table.Version);
    }
    if (!kind.chip.isEmpty())
        text += UString(text.isEmpty() ? "" : ", ") + kind.chip;

    if (findText(code, "ThreadX") >= 0)
        info += UString("Operating system: ThreadX\n");
    const UString compileDate = controllerCompileDate(code);
    if (!compileDate.isEmpty())
        info += UString("Compile date: ") + compileDate + UString("\n");
    info += usprintf("Load address: %08Xh\nEntry point: %08Xh\nCode size: %Xh (%u)\n", table.LoadAddress,
                     table.EntryPoint, table.CodeSize, table.CodeSize);

    const std::string key(firmware.constData() + layout->keyOffset, layout->keySize);
    const std::string stored(firmware.constData() + layout->signatureOffset, layout->keySize);
    const bool valid = controllerSignatureValid(key, stored, firmware.mid(layout->signedOffset));
    const UString check = UString("Signature: ") + UString(valid ? "valid" : "invalid");
    const UModelIndex index = model->addItem(
        localOffset, Types::ControllerFirmware, subtype, UString("HP controller firmware"), text, info + check,
        firmware.left(layout->codeOffset), firmware.mid(layout->codeOffset), UByteArray(), fixed, parent);

    addControllerKey(key, index);
    UString keys = UString("RSA public key:")
        + hexBytes(key, true)
        + UString("\nRSA signature:")
        + hexBytes(stored, true)
        + UString("\n");
    if (layout->hssKeys) {
        for (UINT32 i = 0; i < HP_CONTROLLER_HSS_KEY_COUNT; i++) {
            const UINT32 keyOffset = HP_CONTROLLER_HSS_KEY_OFFSET + i * HP_CONTROLLER_HSS_KEY_SIZE;
            keys += usprintf("HSS public key %u:", i + 1)
                + hexBytes(std::string(firmware.constData() + keyOffset, HP_CONTROLLER_HSS_KEY_SIZE), true)
                + UString("\n");
        }
        keys += UString("HSS signatures: not verified, HSS isn't supported\n");
    }
    securityInfo += usprintf("HP controller firmware found at base %Xh\n", model->base(index))
        + info
        + keys
        + check
        + UString("\n\n");
    if (!valid)
        msgError(ControllerMessages::HpSignatureInvalid, UString("HP controller firmware signature is invalid"),
                 index);

    if (partsSize != 0) {
        if (partsOffset > layout->codeOffset)
            addPadding(model, layout->codeOffset,
                       firmware.mid(layout->codeOffset, partsOffset - layout->codeOffset), index);
        (void)parseHpControllerFirmware(firmware.mid(partsOffset, partsSize), partsOffset, index);
        const UINT32 partsEnd = partsOffset + partsSize;
        if (partsEnd < (UINT32)firmware.size())
            addPadding(model, partsEnd, firmware.mid(partsEnd), index);
    }
    return U_SUCCESS;
}
