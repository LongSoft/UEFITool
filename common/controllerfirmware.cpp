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

#include "formats/controllers/controller_firmware.h"

#include <algorithm>
#include <cstring>
#include <sstream>
#include <string>

#include "bytereader.h"
#include "crypto/rsa.h"
#include "crypto/sha2.h"
#include "ffsparser.h"
#include "intel_fit.h"
#include "messagenumbers.h"
#include "types.h"
#include "zlib/zlib.h"
#include "utility.h"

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

static std::string sha2Hash(const std::string & data, const UINT32 hashSize)
{
    UINT8 hash[SHA384_HASH_SIZE] = { 0 };
    if (hashSize == SHA384_HASH_SIZE)
        sha384(data.data(), (unsigned long)data.size(), hash);
    else
        sha256(data.data(), (unsigned long)data.size(), hash);
    return std::string(reinterpret_cast<const char*>(hash), hashSize);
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

// The texts of the code tell the kind, the chip and the compile date, for firmware that isn't encrypted. Without
// them the item keeps the subtype it has
static void describeControllerCode(const UByteArray & code, CONTROLLER_FIRMWARE_INFO & item)
{
    const ControllerKind kind = controllerKind(code);
    item.subtype = controllerKindSubtype(kind, item.subtype);
    item.text = kind.chip;
    item.info += controllerKindInfo(kind).toString();
    const UString compileDate = controllerCompileDate(code);
    if (!compileDate.isEmpty())
        item.info += UString("Compile date: ") + compileDate + UString("\n");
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
    item.text = fieldText(firmware.constData(), sizeof(header.Signature));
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
    { KEYBOARD_CONTROLLER_SIGNATURE,  0xFFFFFFFF, 0,                  keyboardSize,       describeKeyboard },
    { KEYBOARD_CONTROLLER_SIGNATURE2, 0x00FFFFFF, 0,                  keyboardSize,       describeKeyboard },
    { INSYDE_KEYBOARD_SIGNATURE,      0xFFFFFFFF, 0,                  insydeKeyboardSize, describeInsyde },
    { AMD_IMC_SIGNATURE,              0xFFFFFFFF, AMD_IMC_MARKER_OFFSET, amdImcSize,      describeAmdImc },
    { AMD_XHCI_SIGNATURE,             0xFFFFFFFF, AMD_XHCI_PARTS_OFFSET,  amdXhciPartsSize, describeAmdXhci },
    { AMD_XHCI_SIGNATURE,             0xFFFFFFFF, AMD_XHCI_PARTS_OFFSET2, amdXhciPartsSize, describeAmdXhci },
    { AMD_XHCI_SIGNATURE,             0xFFFFFFFF, AMD_XHCI_OFFSET,    amdXhciSize,        describeAmdXhci },
    { AMD_XHCI_SIGNATURE,             0xFFFFFFFF, AMD_XHCI_OFFSET2,   amdXhciSize,        describeAmdXhci },
    { AMD_PROMONTORY_SIGNATURE,       0xFFFFFFFF, 0,                  amdPromontorySize,  describeAmdPromontory },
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
        if (size != 0 && reader.fits(valueOffset - layout.valueOffset, size))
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
    place.size = (UINT32)size;
    return true;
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
    RawAreaSearch search(*this, data, part);
    search.placeOnly = true;
    RawAreaItem item;
    UINT32 offset = 0;
    UINT64 size = 0;
    while (rawAreaFormats.startAt(search, offset, item) && item.type == Types::ControllerFirmware) {
        (void)item.format->parse(*this, data.mid(offset, item.size), headerSize + offset, part);
        offset += item.size;
    }
    for (const ControllerFirmwareLayout* layout = layoutOfFirmwareAt(reader, offset, size);
         layout && layout->describe; layout = layoutOfFirmwareAt(reader, offset, size)) {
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
    if (!item.publicKey.empty())
        addControllerKey(item.publicKey, index);
    if (model->inImage(index))
        verifyLater(ItemLists::ControllerFirmware, index);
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
    UString info = usprintf("Type: %08Xh\n", type) + controllerKindInfo(kind).toString();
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
