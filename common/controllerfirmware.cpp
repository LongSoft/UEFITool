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

#include <string>

#include "bytereader.h"
#include "crypto/rsa.h"
#include "ffsparser.h"
#include "hprangetable.h"
#include "intel_fit.h"
#include "types.h"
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
static UINT32 hpControllerPartsSize(const ByteReader & reader, const UINT32 offset)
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
    return (UINT32)size;
}

// The size of the block with its signature. Only the one layout with a key in the header is known
static UINT64 smscControllerSize(const ByteReader & reader, const UINT32 offset)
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

UINT32 controllerFirmwareSize(const UByteArray & data, const UINT32 offset)
{
    const ByteReader reader(data);
    UINT32 signature = 0;
    UINT32 type = 0;
    if (!reader.read(offset, signature))
        return 0;
    if (signature == HP_CONTROLLER_PARTS_SIGNATURE)
        return hpControllerPartsSize(reader, offset);
    if (signature == SMSC_CONTROLLER_SIGNATURE) {
        const UINT64 smscSize = smscControllerSize(reader, offset);
        return reader.fits(offset, smscSize) ? (UINT32)smscSize : 0;
    }
    if (signature != HP_CONTROLLER_SIGNATURE || !reader.read((UINT64)offset + sizeof(signature), type))
        return 0;

    UINT64 size = 0;
    if (type == HP_CONTROLLER_TYPE_LOADER) {
        HP_CONTROLLER_LOADER_HEADER loader;
        if (!reader.read(offset, loader) || loader.CodeSize == 0)
            return 0;
        size = sizeof(loader) + (UINT64)loader.CodeSize;
    }
    else {
        // The controller's code holds the signature too, so an unknown type is no reason for a message
        const HpControllerLayout* layout = hpControllerLayout(type);
        HP_CONTROLLER_LOAD_TABLE table;
        if (!layout || !reader.read((UINT64)offset + layout->tableOffset, table) || table.CodeSize == 0)
            return 0;
        size = (UINT64)layout->codeOffset + table.CodeSize + table.SmallBlockSize + table.DataSize;
    }
    return reader.fits(offset, size) ? (UINT32)size : 0;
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

static UString controllerKindText(const ControllerKind & kind)
{
    return UString(kind.superIo ? "Super I/O" : kind.embeddedController ? "Embedded controller" : "");
}

static UString controllerKindInfo(const UString & kindText, const ControllerKind & kind)
{
    UString info;
    if (!kindText.isEmpty())
        info += UString("Kind: ") + kindText + UString("\n");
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

USTATUS FfsParser::parseSmscControllerFirmware(const UByteArray & firmware, const UINT32 localOffset,
                                               const UModelIndex & parent)
{
    SMSC_CONTROLLER_HEADER header;
    if (!ByteReader(firmware).read(0, header))
        return U_INVALID_PARAMETER;
    const UINT32 payloadSize = (UINT32)header.PayloadBlocks * SMSC_CONTROLLER_PAYLOAD_BLOCK_SIZE;
    const UByteArray payload = firmware.mid(sizeof(header), payloadSize);
    const UByteArray tail = firmware.mid(sizeof(header) + payloadSize);

    const ControllerKind kind = controllerKind(payload);
    UString text = controllerKindText(kind);
    UString info = usprintf("Header version: %u\nFlags: %02X%02X%02Xh\n", header.Version, header.Flags[2],
                            header.Flags[1], header.Flags[0])
        + controllerKindInfo(text, kind);
    if (!kind.chip.isEmpty())
        text += UString(text.isEmpty() ? "" : ", ") + kind.chip;
    const UString compileDate = controllerCompileDate(payload);
    if (!compileDate.isEmpty())
        info += UString("Compile date: ") + compileDate + UString("\n");
    info += usprintf("Load address: %08Xh\nEntry point: %08Xh\nCode size: %Xh (%u)\n", header.LoadAddress,
                     header.EntryPoint, payloadSize, payloadSize);

    // Genuine firmware can have a header signature made with another key, so only the payload's is checked
    const std::string key(reinterpret_cast<const char*>(header.Modulus), sizeof(header.Modulus));
    const std::string stored(tail.constData(), tail.size());
    const bool valid = controllerSignatureValid(key, stored, payload);
    const UString check = UString("Signature check: ") + UString(valid ? "passed" : "failed");
    const UModelIndex index =
        model->addItem(localOffset, Types::ControllerFirmware, Subtypes::SmscControllerFirmware,
                       UString("SMSC controller firmware"), text, info + check, firmware.left(sizeof(header)),
                       payload, tail, fixedStateInRawArea(model, parent), parent);
    addControllerKey(key, index);
    securityInfo += usprintf("SMSC controller firmware found at base %Xh\n", model->base(index))
        + info
        + UString("RSA public key:")
        + hexBytes(key, true)
        + UString("\nRSA signature:")
        + hexBytes(stored, true)
        + UString("\n")
        + check
        + UString("\n\n");
    if (!valid)
        msg(usprintf("%s: SMSC controller firmware signature is invalid", __FUNCTION__), index);
    return U_SUCCESS;
}

USTATUS FfsParser::parseControllerFirmware(const UByteArray & firmware, const UINT32 localOffset,
                                           const UModelIndex & parent)
{
    const ByteReader reader(firmware);
    const ItemFixedState fixed = fixedStateInRawArea(model, parent);
    UINT32 signature = 0;
    UINT32 type = 0;
    if (!reader.read(0, signature) || !reader.read(sizeof(signature), type))
        return U_INVALID_PARAMETER;

    if (signature == SMSC_CONTROLLER_SIGNATURE)
        return parseSmscControllerFirmware(firmware, localOffset, parent);

    if (signature == HP_CONTROLLER_PARTS_SIGNATURE) {
        const UINT32 headerSize = sizeof(HP_CONTROLLER_PARTS_HEADER);
        const UModelIndex index =
            model->addItem(localOffset, Types::ControllerFirmware, Subtypes::HpControllerParts,
                           UString("HP controller parts"), UString(), usprintf("Number of parts: %u", type),
                           firmware.left(headerSize), firmware.mid(headerSize), UByteArray(), fixed, parent);
        HP_CONTROLLER_PART_HEADER part;
        for (UINT64 offset = headerSize; reader.read(offset, part); offset = (UINT64)part.Offset + part.Size) {
            model->addItem((UINT32)offset, Types::ControllerFirmware, Subtypes::HpControllerPart,
                           hpControllerPartTag(part.Tag), UString(),
                           usprintf("Tag: %08Xh\nData offset: %Xh\nData size: %Xh (%u)", part.Tag, part.Offset,
                                    part.Size, part.Size),
                           firmware.mid((UINT32)offset, sizeof(part)), firmware.mid(part.Offset, part.Size),
                           UByteArray(), fixed, index);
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
        model->addItem(localOffset, Types::ControllerFirmware, Subtypes::HpControllerLoader,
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
            partsSize = hpControllerPartsSize(reader, offset);
        }
    }

    const UByteArray code = firmware.mid(layout->codeOffset);
    const ControllerKind kind = controllerKind(code);
    const bool controller = kind.superIo || kind.embeddedController;
    UString text = controllerKindText(kind);
    if (!controller && kind.chip.isEmpty() && partsSize != 0)
        text = UString("Parts only");
    UString info = usprintf("Type: %08Xh\n", type) + controllerKindInfo(text, kind);

    // The version is written in the way the firmware of each kind is known by
    if (table.Version != 0 && controller) {
        const UString version = usprintf(kind.superIo ? "%X.%X.%X" : "%02X.%02X.%02X", table.Version >> 16,
                                         (table.Version >> 8) & 0xFF, table.Version & 0xFF);
        text += UString(" ") + version;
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
    const UString check = UString("Signature check: ") + UString(valid ? "passed" : "failed");
    const UModelIndex index =
        model->addItem(localOffset, Types::ControllerFirmware, Subtypes::HpControllerFirmware,
                       UString("HP controller firmware"), text, info + check, firmware.left(layout->codeOffset),
                       firmware.mid(layout->codeOffset), UByteArray(), fixed, parent);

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
        keys += UString("HSS signatures: not checked\n");
    }
    securityInfo += usprintf("HP controller firmware found at base %Xh\n", model->base(index))
        + info
        + keys
        + check
        + UString("\n\n");
    if (!valid)
        msg(usprintf("%s: HP controller firmware signature is invalid", __FUNCTION__), index);

    if (partsSize != 0) {
        if (partsOffset > layout->codeOffset)
            addPadding(model, layout->codeOffset,
                       firmware.mid(layout->codeOffset, partsOffset - layout->codeOffset), index);
        (void)parseControllerFirmware(firmware.mid(partsOffset, partsSize), partsOffset, index);
        const UINT32 partsEnd = partsOffset + partsSize;
        if (partsEnd < (UINT32)firmware.size())
            addPadding(model, partsEnd, firmware.mid(partsEnd), index);
    }
    return U_SUCCESS;
}
