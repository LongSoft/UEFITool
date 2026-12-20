/* hp_controller_firmware.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of the firmware of embedded controllers and Super I/O chips in HP's business PCs.
 */

#include "hp_controller_firmware.h"

#include <string>

#include "../../bytereader.h"
#include "../../crypto/lms.h"
#include "../../messages.h"
#include "../../parsercontext.h"
#include "../../records.h"
#include "../../types.h"
#include "../../utility.h"
#include "../controllers/controller_firmware.h"
#include "../formats.h"

// What the code of some firmware has in it
#define HP_LOADER_NAME     "HP EpSC"
#define HP_LOADER_VERSION  " FW v"
#define HP_LOADER_MAX_TEXT 64
#define THREADX_TEXT       "ThreadX"

// Where the parts of a signed block stand. The key and the signatures are little-endian, and the signed data ends
// where the block does. The key's own signature isn't verified, as the key that made it isn't in the block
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

// The signed block at the offset, if its type is known
struct HpControllerBlock {
    UINT32 type;
    const HpControllerLayout* layout;
    HP_CONTROLLER_LOAD_TABLE table;
};

static bool readBlock(const ByteReader & reader, const UINT32 offset, HpControllerBlock & block)
{
    if (!reader.read((UINT64)offset + sizeof(UINT32), block.type))
        return false;
    for (size_t i = 0; i < sizeof(hpControllerLayouts) / sizeof(hpControllerLayouts[0]); i++) {
        block.layout = &hpControllerLayouts[i];
        if (block.layout->type == block.type)
            return reader.read((UINT64)offset + block.layout->tableOffset, block.table);
    }
    return false;
}

// The controller's code holds the signature too, so an unknown type is no reason for a message
UINT32 hpControllerFirmwareSize(RawAreaSearch & search, const UINT32 offset)
{
    HpControllerBlock block;
    if (!readBlock(search.reader, offset, block) || block.table.CodeSize == 0)
        return 0;
    const UINT64 size = (UINT64)block.layout->codeOffset
        + block.table.CodeSize
        + block.table.SmallBlockSize
        + block.table.DataSize;
    if (!search.reader.fits(offset, size))
        return 0;
    return (UINT32)size;
}

UINT32 hpControllerLoaderSize(RawAreaSearch & search, const UINT32 offset)
{
    HP_CONTROLLER_LOADER_HEADER loader;
    if (!search.reader.read(offset, loader) || loader.Type != HP_CONTROLLER_TYPE_LOADER || loader.CodeSize == 0)
        return 0;
    const UINT64 size = sizeof(loader) + (UINT64)loader.CodeSize;
    if (!search.reader.fits(offset, size))
        return 0;
    return (UINT32)size;
}

// The name and version that the loader prints, "HP EpSC 24 L1 FW v14.00.00.00", next to those of other parts
static UString loaderVersion(const UByteArray & data)
{
    for (int found = findText(data, HP_LOADER_NAME); found >= 0;
         found = findText(data, HP_LOADER_NAME, found + 1)) {
        const UString version = printableText(data, (UINT32)found, HP_LOADER_MAX_TEXT);
        const int versionOffset = findText(data, HP_LOADER_VERSION, found);
        if (versionOffset >= 0 && versionOffset < found + (int)version.length())
            return version;
    }
    return UString();
}

USTATUS parseHpControllerLoader(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                                const UModelIndex & parent)
{
    HP_CONTROLLER_LOADER_HEADER loader;
    if (!ByteReader(data).read(0, loader))
        return U_INVALID_PARAMETER;
    const UString version = loaderVersion(data);
    ItemInfo info;
    info.hex("Type", loader.Type, 8);
    if (!version.isEmpty())
        info.text("Version", version);
    info.hex("Load address", loader.LoadAddress, 8);
    info.hex("Entry point", loader.EntryPoint, 8);
    info.size("Code size", loader.CodeSize);
    context.model->addItem(localOffset, Types::ControllerFirmware, Subtypes::ControllerFirmwareLoader,
                           UString("HP controller loader"), version, info.toString(), data.left(sizeof(loader)),
                           data.mid(sizeof(loader)), UByteArray(), fixedStateInRawArea(context.model, parent),
                           parent);
    return U_SUCCESS;
}

// The tag of a part as text, without the flag in its top bit, or an empty string if it isn't one
static UString partTag(const UINT32 tag)
{
    const UINT32 letters = tag & 0x7FFFFFFF;
    std::string text;
    for (int byte = (int)sizeof(letters) - 1; byte >= 0; byte--) {
        const char c = (char)(letters >> (8 * byte));
        const bool isLetter = c >= 'A' && c <= 'Z';
        const bool isDigit = c >= '0' && c <= '9';
        if (!isLetter && !isDigit)
            return UString();
        text += c;
    }
    return UString(text.c_str());
}

// The parts follow each other without alignment, each directly behind its header
static UINT32 partsSize(const ByteReader & reader, const UINT32 offset)
{
    HP_CONTROLLER_PARTS_HEADER header;
    if (!reader.read(offset, header) || header.Count == 0 || header.Count > HP_CONTROLLER_PARTS_MAX_COUNT)
        return 0;
    UINT64 size = sizeof(header);
    for (UINT32 i = 0; i < header.Count; i++) {
        HP_CONTROLLER_PART_HEADER part;
        if (!reader.read(offset + size, part) || partTag(part.Tag).isEmpty())
            return 0;
        if (part.Offset != size + sizeof(part)
            || part.Size == 0
            || !reader.fits((UINT64)offset + part.Offset, part.Size))
            return 0;
        size = (UINT64)part.Offset + part.Size;
    }
    return (UINT32)size;
}

UINT32 hpControllerPartsSize(RawAreaSearch & search, const UINT32 offset)
{
    return partsSize(search.reader, offset);
}

// A part can hold firmware and configurations of the other controllers on the board, one behind the other
static void parsePart(ParserContext & context, const UByteArray & data, const UModelIndex & part)
{
    RawAreaSearch search(context, data, part);
    search.placeOnly = true;
    RawAreaItem item;
    const UINT32 headerSize = sizeof(HP_CONTROLLER_PART_HEADER);
    UINT32 offset = 0;
    while (rawAreaFormats.startAt(search, offset, item) && isControllerFirmware(item.type)) {
        if (item.format->parse(context, data.mid(offset, item.size), headerSize + offset, part) != U_SUCCESS)
            break;
        offset += item.size;
    }
    if (offset != 0 && offset < (UINT32)data.size())
        addPadding(context.model, headerSize + offset, data.mid(offset), part);
}

USTATUS parseHpControllerParts(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                               const UModelIndex & parent)
{
    const ByteReader reader(data);
    HP_CONTROLLER_PARTS_HEADER header;
    if (!reader.read(0, header))
        return U_INVALID_PARAMETER;
    TreeModel* model = context.model;
    const ItemFixedState fixed = fixedStateInRawArea(model, parent);
    ItemInfo info;
    info.number("Number of parts", header.Count);
    const UModelIndex index =
        model->addItem(localOffset, Types::ControllerFirmware, Subtypes::ControllerFirmwareParts,
                       UString("HP controller parts"), UString(), info.toString(), data.left(sizeof(header)),
                       data.mid(sizeof(header)), UByteArray(), fixed, parent);
    UINT32 offset = sizeof(header);
    HP_CONTROLLER_PART_HEADER part;
    while (reader.read(offset, part)) {
        const UByteArray partData = data.mid(part.Offset, part.Size);
        ItemInfo partInfo;
        partInfo.hex("Tag", part.Tag, 8);
        partInfo.hex("Data offset", part.Offset);
        partInfo.size("Data size", part.Size);
        const UModelIndex partIndex = model->addItem(
            offset, Types::ControllerFirmware, Subtypes::ControllerFirmwarePart, partTag(part.Tag), UString(),
            partInfo.toString(), data.mid(offset, sizeof(part)), partData, UByteArray(), fixed, index);
        parsePart(context, partData, partIndex);
        offset = part.Offset + part.Size;
    }
    return U_SUCCESS;
}

// The parts in the otherwise erased code area of a block, whose place no field names
struct HpInnerParts {
    UINT32 offset;
    UINT32 size; // 0 if there are none
};

static HpInnerParts findInnerParts(const ByteReader & reader, const UINT32 codeOffset)
{
    HpInnerParts parts = { codeOffset, 0 };
    UINT32 signature = 0;
    for (UINT32 offset = codeOffset; parts.size == 0 && reader.read(offset, signature); offset++) {
        if (signature != HP_CONTROLLER_PARTS_SIGNATURE)
            continue;
        parts.offset = offset;
        parts.size = partsSize(reader, offset);
    }
    return parts;
}

// The version is written in the way the firmware of each kind is known by
static void describeVersion(const UINT32 version, const ControllerKind & kind, ControllerFirmwareInfo & item)
{
    if (version == 0 || (!kind.superIo && !kind.embeddedController)) {
        item.info.hex("Version", version, 8);
        return;
    }
    const char* format = kind.superIo ? "%X.%X.%X" : "%02X.%02X.%02X";
    item.text = usprintf(format, version >> 16, (UINT8)(version >> 8), (UINT8)version);
    item.info.text("Version", item.text + usprintf(" (%08Xh)", version));
}

static void describeBlock(const HpControllerBlock & block, const UByteArray & code, const bool hasParts,
                          ControllerFirmwareInfo & item)
{
    const ControllerKind kind = controllerKind(code);
    const bool isController = kind.superIo || kind.embeddedController;
    const bool isPartsOnly = !isController && kind.chip.isEmpty() && hasParts;
    item.info.hex("Type", block.type, 8);
    item.info.add(controllerKindInfo(kind));
    item.type = controllerKindType(kind, item.type);
    if (isPartsOnly)
        item.info.text("Kind", "Parts only");
    describeVersion(block.table.Version, kind, item);
    if (!kind.chip.isEmpty()) {
        if (!item.text.isEmpty())
            item.text += UString(", ");
        item.text += kind.chip;
    }
    if (findText(code, THREADX_TEXT) >= 0)
        item.info.text("Operating system", "ThreadX");
    const UString compileDate = controllerCompileDate(code);
    if (!compileDate.isEmpty())
        item.info.text("Compile date", compileDate);
    item.info.hex("Load address", block.table.LoadAddress, 8);
    item.info.hex("Entry point", block.table.EntryPoint, 8);
    item.info.size("Code size", block.table.CodeSize);
}

// Two fields of the newest type, shown as they are: a number not known, and a mask whose bit matches the key of
// the HSS signature of the code, which the verification doesn't rely on
static void describeHssFields(const ByteReader & reader, ControllerFirmwareInfo & item)
{
    UINT16 unknown = 0;
    UINT16 codeKeyMask = 0;
    if (reader.read(HP_CONTROLLER_HSS_UNKNOWN, unknown))
        item.info.hex("Unknown", unknown, 4);
    if (reader.read(HP_CONTROLLER_HSS_CODE_KEY_MASK, codeKeyMask))
        item.info.hex("Code key mask", codeKeyMask, 4);
}

UByteArray hpControllerHssKeys(const UByteArray & header)
{
    HpControllerBlock block;
    if (!readBlock(ByteReader(header), 0, block) || !block.layout->hssKeys)
        return UByteArray();
    return header.mid(HP_CONTROLLER_HSS_KEY_OFFSET, HP_CONTROLLER_HSS_KEYS * HP_CONTROLLER_HSS_KEY_SIZE);
}

// A key whose types aren't supported can't tell, and those alone leave the signature not verified
HpHssSignature verifyHpHssSignature(const UByteArray & keys, const UByteArray & signature,
                                    const UByteArray & signedData)
{
    HpHssSignature result = { 0, false };
    if (keys.size() != HP_CONTROLLER_HSS_KEYS * HP_CONTROLLER_HSS_KEY_SIZE)
        return result;
    const UByteArray digest = hashOf(TCG_HASH_ALGORITHM_ID_SHA512, signedData);
    for (UINT32 i = 0; i < HP_CONTROLLER_HSS_KEYS; i++) {
        const UByteArray key = keys.mid((int)(i * HP_CONTROLLER_HSS_KEY_SIZE), HSS_PUBLIC_KEY_SIZE);
        const hss_signature_check check = hss_check_signature(
            reinterpret_cast<const uint8_t*>(key.constData()),
            reinterpret_cast<const uint8_t*>(signature.constData()), (uint32_t)signature.size(),
            reinterpret_cast<const uint8_t*>(digest.constData()), (uint32_t)digest.size());
        if (check == HSS_SIGNATURE_NOT_SUPPORTED)
            continue;
        result.verified = true;
        if (check == HSS_SIGNATURE_VALID) {
            result.key = i + 1;
            return result;
        }
    }
    return result;
}

static UINT8 hssResult(const HpHssSignature & signature)
{
    if (!signature.verified)
        return IntegrityResults::NotVerified;
    return integrityResultOf(signature.key != 0);
}

static void addHssResult(ControllerFirmwareInfo & item, const HpHssSignature & signature, const char* label,
                         const char* signedLabel)
{
    if (!signature.verified) {
        item.results.notVerified(label, "the keys aren't supported");
        return;
    }
    item.results.result(label, signature.key != 0);
    if (signature.key == 0)
        return;
    ItemInfo keyLine;
    keyLine.text(signedLabel, usprintf("HSS public key %u", signature.key));
    item.keys += keyLine.toString();
}

// The keys and the two signatures of the newest type. Both signatures lie outside the data they sign
static void verifyHssSignatures(const UByteArray & firmware, const HpControllerLayout & layout,
                                ControllerFirmwareInfo & item)
{
    static const char* const labels[] = { "HSS public key 1", "HSS public key 2", "HSS public key 3",
                                          "HSS public key 4" };
    for (UINT32 i = 0; i < HP_CONTROLLER_HSS_KEYS; i++) {
        const UINT32 keyOffset = HP_CONTROLLER_HSS_KEY_OFFSET + i * HP_CONTROLLER_HSS_KEY_SIZE;
        item.addKey(labels[i], byteString(firmware.mid(keyOffset, HP_CONTROLLER_HSS_KEY_SIZE)));
    }
    const UByteArray publicKeys = hpControllerHssKeys(firmware);
    const HpHssSignature keys = verifyHpHssSignature(
        publicKeys, firmware.mid(HP_CONTROLLER_HSS_KEYS_SIGNATURE, HP_CONTROLLER_HSS_SIGNATURE_SIZE),
        firmware.left(HP_CONTROLLER_HSS_KEYS_SIGNATURE));
    const HpHssSignature code = verifyHpHssSignature(
        publicKeys, firmware.mid(HP_CONTROLLER_HSS_CODE_SIGNATURE, HP_CONTROLLER_HSS_SIGNATURE_SIZE),
        firmware.mid((int)layout.tableOffset));
    const ItemRange keysCovered = { 0, HP_CONTROLLER_HSS_KEYS_SIGNATURE };
    const ItemRange keysOwn = { HP_CONTROLLER_HSS_KEYS_SIGNATURE, HP_CONTROLLER_HSS_SIGNATURE_SIZE };
    const ItemRange codeCovered = { layout.tableOffset, (UINT32)firmware.size() - layout.tableOffset };
    const ItemRange codeOwn = { HP_CONTROLLER_HSS_CODE_SIGNATURE, HP_CONTROLLER_HSS_SIGNATURE_SIZE };
    item.addSignature(TCG_HASH_ALGORITHM_ID_SHA512, hssResult(keys), keysCovered, keysOwn);
    item.addSignature(TCG_HASH_ALGORITHM_ID_SHA512, hssResult(code), codeCovered, codeOwn);
    addHssResult(item, keys, "HSS signature of the keys", "Keys signed with");
    addHssResult(item, code, "HSS signature of the code", "Code signed with");
    if (keys.verified && keys.key == 0)
        item.addError(ControllerMessages::HpHssKeysSignatureInvalid, "HSS signature of the keys is invalid");
    if (code.verified && code.key == 0)
        item.addError(ControllerMessages::HpHssCodeSignatureInvalid, "HSS signature of the code is invalid");
}

USTATUS parseHpControllerFirmware(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                                  const UModelIndex & parent)
{
    const ByteReader reader(data);
    HpControllerBlock block;
    if (!readBlock(reader, 0, block))
        return U_INVALID_PARAMETER;
    const HpControllerLayout & layout = *block.layout;
    const HpInnerParts parts = findInnerParts(reader, layout.codeOffset);
    ControllerFirmwareInfo item("HP controller firmware", Types::ControllerFirmware,
                                Subtypes::HpControllerFirmware);
    item.headerSize = layout.codeOffset;
    describeBlock(block, data.mid(layout.codeOffset), parts.size != 0, item);
    if (layout.hssKeys)
        describeHssFields(reader, item);

    item.publicKey = byteString(data.mid(layout.keyOffset, layout.keySize));
    const std::string signature = byteString(data.mid(layout.signatureOffset, layout.keySize));
    const bool valid = controllerSignatureValid(item.publicKey, signature, data.mid(layout.signedOffset));
    item.addKey("RSA public key", item.publicKey);
    item.addKey("RSA signature", signature);
    // Nothing covers the type in front of the key
    const bool isRsa2048 = layout.keySize == RSA_2048_KEY_SIZE;
    const UINT16 algorithm = isRsa2048 ? TCG_HASH_ALGORITHM_ID_SHA256 : TCG_HASH_ALGORITHM_ID_SHA384;
    const ItemRange covered = { layout.signedOffset, (UINT32)data.size() - layout.signedOffset };
    const ItemRange own = { layout.keyOffset, layout.signedOffset - layout.keyOffset };
    item.addSignature(algorithm, integrityResultOf(valid), covered, own);
    item.results.result("Signature", valid);
    if (!valid)
        item.addError(ControllerMessages::HpSignatureInvalid, "signature is invalid");
    if (layout.hssKeys)
        verifyHssSignatures(data, layout, item);
    const UModelIndex index = addControllerFirmware(context, data, localOffset, parent, item);
    if (parts.size == 0)
        return U_SUCCESS;

    if (parts.offset > layout.codeOffset)
        addPadding(context.model, layout.codeOffset, data.mid(layout.codeOffset, parts.offset - layout.codeOffset),
                   index);
    (void)parseHpControllerParts(context, data.mid(parts.offset, parts.size), parts.offset, index);
    const UINT32 partsEnd = parts.offset + parts.size;
    if (partsEnd < (UINT32)data.size())
        addPadding(context.model, partsEnd, data.mid(partsEnd), index);
    return U_SUCCESS;
}
