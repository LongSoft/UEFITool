/* controller_firmware.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 What the parsers of controller firmware share.
 */

#include "controller_firmware.h"

#include "../../crypto/rsa.h"
#include "../../parsercontext.h"
#include "../../records.h"
#include "../../types.h"
#include "../../utility.h"

#define MIN_TEXT_SIZE 4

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

void ControllerFirmwareInfo::addKey(const char* label, const std::string & bytes)
{
    keys += UString(label) + UString(":") + hexBytes(bytes, true) + UString("\n");
}

void ControllerFirmwareInfo::addHash(const UINT16 algorithm, const bool valid, const ItemRange & covered,
                                     const ItemRange & own)
{
    const UINT8 result = integrityResultOf(valid);
    const ItemProtection protection = { IntegrityMechanisms::ControllerHash, algorithm, result, covered, own };
    protections.push_back(protection);
}

void ControllerFirmwareInfo::addSignature(const UINT16 algorithm, const UINT8 result, const ItemRange & covered,
                                          const ItemRange & own)
{
    const ItemProtection protection = { IntegrityMechanisms::ControllerSignature, algorithm, result, covered,
                                        own };
    protections.push_back(protection);
}

UModelIndex addControllerFirmware(ParserContext & context, const UByteArray & firmware, const UINT32 localOffset,
                                  const UModelIndex & parent, const ControllerFirmwareInfo & item)
{
    TreeModel* model = context.model;
    const UINT32 bodySize = (UINT32)firmware.size() - item.headerSize - item.tailSize;
    const UModelIndex index =
        model->addItem(localOffset, item.type, item.subtype, item.name, item.text,
                       item.info.toString() + item.results.toString(), firmware.left(item.headerSize),
                       firmware.mid(item.headerSize, bodySize), firmware.mid(item.headerSize + bodySize), parent);
    if (!item.publicKey.empty())
        context.addControllerKey(item.publicKey, index);
    if (model->inImage(index))
        context.verifyLater(ItemLists::ControllerFirmware, index);
    for (size_t i = 0; i < item.protections.size(); i++)
        context.addOwnProtection(index, item.protections[i]);
    if (!item.keys.isEmpty()) {
        context.securityInfo += item.name + usprintf(" found at base %Xh\n", model->base(index));
        context.securityInfo += item.info.toString() + item.keys;
        context.securityInfo += item.results.toString() + UString("\n");
    }
    for (size_t i = 0; i < item.errors.size(); i++)
        context.msgError(item.errors[i].number, item.name + UString(" ") + item.errors[i].text, index);
    return index;
}

bool isControllerFirmware(const UINT8 type)
{
    switch (type) {
        case Types::ControllerFirmware:
        case Types::EmbeddedControllerFirmware:
        case Types::SuperIoFirmware:
        case Types::KeyboardControllerFirmware:
        case Types::UsbControllerFirmware:
        case Types::UsbcControllerFirmware:
        case Types::ThunderboltFirmware:
        case Types::ChipsetFirmware:
        case Types::PowerUnitFirmware:          return true;
        default:                                return false;
    }
}

int findText(const UByteArray & data, const char* text, const int from)
{
    return data.indexOf(UByteArray(text, (int)std::string(text).size()), from);
}

UString printableText(const UByteArray & data, const UINT32 offset, const UINT32 maxSize)
{
    std::string text;
    for (UINT32 i = offset; i < (UINT32)data.size() && i < offset + maxSize; i++) {
        const char c = data.at((int)i);
        if (c < ' ' || c > '~')
            break;
        text += c;
    }
    const size_t first = text.find_first_not_of(' ');
    if (first == std::string::npos)
        return UString();
    text = text.substr(first, text.find_last_not_of(' ') - first + 1);
    if (text.size() < MIN_TEXT_SIZE)
        return UString();
    return UString(text.c_str());
}

bool isBlankData(const UByteArray & data)
{
    return isUniformByte(data, ERASED_BYTE) || isUniformByte(data, 0);
}

// A Super I/O prints its version like this. A few embedded controllers do too, but only they handle batteries
ControllerKind controllerKind(const UByteArray & code)
{
    ControllerKind kind;
    kind.superIo = findText(code, "FW version:") >= 0 && findText(code, "attery") < 0;
    kind.embeddedController = !kind.superIo && findText(code, "EC ") >= 0;
    const bool isController = kind.superIo || kind.embeddedController;
    for (size_t i = 0; i < sizeof(controllerChips) / sizeof(controllerChips[0]); i++) {
        if (controllerChips[i].controller == isController && findText(code, controllerChips[i].text) >= 0) {
            kind.chip = UString(controllerChips[i].text);
            kind.chipVendor = UString(controllerChips[i].vendor);
            break;
        }
    }
    return kind;
}

UINT8 controllerKindType(const ControllerKind & kind, const UINT8 otherwise)
{
    if (kind.superIo)
        return Types::SuperIoFirmware;
    if (kind.embeddedController)
        return Types::EmbeddedControllerFirmware;
    return otherwise;
}

ItemInfo controllerKindInfo(const ControllerKind & kind)
{
    ItemInfo info;
    if (kind.superIo)
        info.text("Kind", "Super I/O");
    else if (kind.embeddedController)
        info.text("Kind", "Embedded controller");
    if (!kind.chip.isEmpty())
        info.text("Chip", kind.chipVendor + kind.chip);
    return info;
}

// Whether the text is a date as the compiler writes it, "Jul  4 2026"
static bool isCompileDate(const std::string & text)
{
    // A month of three letters, then the day and the year, each behind a space. The day is a space and a digit
    // before the 10th
    const size_t daySpace = 3;
    const size_t yearSpace = 6;
    for (size_t i = 0; i < text.size(); i++) {
        const char c = text[i];
        bool fits = c >= '0' && c <= '9';
        if (i < daySpace)
            fits = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
        else if (i == daySpace || i == yearSpace)
            fits = c == ' ';
        else if (i == daySpace + 1)
            fits = fits || c == ' ';
        if (!fits)
            return false;
    }
    return true;
}

// The linker puts the date in front of the text that prints it. Libraries have such a date too, but print it with
// a text that starts with their name
UString controllerCompileDate(const UByteArray & code)
{
    const int dateSize = 11;
    const std::string printed = std::string(1, '\n') + "Compile ";
    int end = findText(code, printed.c_str());
    while (end > 0 && code.at(end - 1) == '\0')
        end--;
    if (end < dateSize)
        return UString();
    const std::string date(code.constData() + end - dateSize, dateSize);
    if (!isCompileDate(date))
        return UString();
    return UString(date.c_str());
}

void describeControllerCode(const UByteArray & code, ControllerFirmwareInfo & item)
{
    const ControllerKind kind = controllerKind(code);
    item.type = controllerKindType(kind, item.type);
    item.text = kind.chip;
    item.info.add(controllerKindInfo(kind));
    const UString compileDate = controllerCompileDate(code);
    if (!compileDate.isEmpty())
        item.info.text("Compile date", compileDate);
}

bool controllerSignatureValid(const std::string & key, const std::string & signature, const UByteArray & data)
{
    const std::string modulus(key.rbegin(), key.rend());
    const std::string value(signature.rbegin(), signature.rend());
    UINT16 scheme = TCG_SIGNATURE_SCHEME_ID_RSAPSS;
    UINT16 algorithm = TCG_HASH_ALGORITHM_ID_SHA384;
    if (key.size() == RSA_2048_KEY_SIZE) {
        scheme = TCG_SIGNATURE_SCHEME_ID_RSASSA;
        algorithm = TCG_HASH_ALGORITHM_ID_SHA256;
    }
    return rsa_check_signature(reinterpret_cast<const UINT8*>(modulus.data()), (UINT32)modulus.size(),
                               CONTROLLER_RSA_EXPONENT, reinterpret_cast<const UINT8*>(value.data()),
                               (UINT32)value.size(), scheme, algorithm,
                               reinterpret_cast<const UINT8*>(data.constData()), (UINT32)data.size())
        == RSA_SIGNATURE_VALID;
}

bool controllerPssSignatureValid(const std::string & key, const UINT32 exponent, const std::string & signature,
                                 const UByteArray & data)
{
    return rsa_check_signature(reinterpret_cast<const UINT8*>(key.data()), (UINT32)key.size(), exponent,
                               reinterpret_cast<const UINT8*>(signature.data()), (UINT32)signature.size(),
                               TCG_SIGNATURE_SCHEME_ID_RSAPSS, TCG_HASH_ALGORITHM_ID_SHA256,
                               reinterpret_cast<const UINT8*>(data.constData()), (UINT32)data.size())
        == RSA_SIGNATURE_VALID;
}

UINT32 sumOfBytes(const UByteArray & data)
{
    UINT32 sum = 0;
    for (int i = 0; i < (int)data.size(); i++)
        sum += (UINT8)data.at(i);
    return sum;
}
