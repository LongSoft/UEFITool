/* controller_firmware.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 What the parsers of controller firmware share. The firmware of embedded controllers and of the other controllers
 on the board lies next to the BIOS. The controllers read it from the flash themselves, so no file system holds
 it, and only its own headers tell where it starts and ends.
 */

#ifndef CONTROLLER_FIRMWARE_H
#define CONTROLLER_FIRMWARE_H

#include <string>
#include <vector>

#include "../../basetypes.h"
#include "../../iteminfo.h"
#include "../../messages.h"
#include "../../parsercontext.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"
#include "../../ustring.h"

struct ParserContext;

#define CONTROLLER_RSA_EXPONENT 0x10001 // Of every key that is stored without one
#define RSA_2048_KEY_SIZE       0x100

// What an item of controller firmware shows besides its bytes
struct ControllerFirmwareInfo {
    ControllerFirmwareInfo(const char* itemName, const UINT8 itemType, const UINT8 itemSubtype)
        : name(itemName),
          type(itemType),
          subtype(itemSubtype),
          headerSize(0),
          tailSize(0)
    { }

    // Adds a message for the item, whose text follows the name
    void addError(const UINT32 number, const char* error)
    {
        errors.push_back(MessageText(number, UString(error)));
    }
    // Adds a key or a signature, which only the Security tab lists
    void addKey(const char* label, const std::string & bytes);
    // Add what a hash or a signature covers, which is recorded with the item
    void addHash(const UINT16 algorithm, const bool valid, const ItemRange & covered, const ItemRange & own);
    void addSignature(const UINT16 algorithm, const UINT8 result, const ItemRange & covered,
                      const ItemRange & own);

    UString name;
    UINT8 type;    // The kind of controller
    UINT8 subtype; // Its vendor, or which piece it is
    UString text;
    ItemInfo info;
    ItemInfo results; // Of the hashes and signatures, shown behind the info
    UString keys;
    UINT32 headerSize;
    UINT32 tailSize;
    std::string publicKey; // An RSA key that HP's signed ranges may need
    std::vector<MessageText> errors;
    std::vector<ItemProtection> protections;
};

// Adds the item with its messages and its part of the Security tab
UModelIndex addControllerFirmware(ParserContext & context, const UByteArray & firmware, const UINT32 localOffset,
                                  const UModelIndex & parent, const ControllerFirmwareInfo & item);

// Whether items of the type are firmware of a controller, of whatever kind
bool isControllerFirmware(const UINT8 type);

// Where the text starts in the data, or -1
int findText(const UByteArray & data, const char* text, const int from = 0);

// The text at the offset up to the first byte that isn't printable, without spaces around it, or an empty string
// if it is too short to tell anything
UString printableText(const UByteArray & data, const UINT32 offset, const UINT32 maxSize);

// Whether the data is blank, all FFh or all 00h
bool isBlankData(const UByteArray & data);

// What the texts in the code tell about the firmware, as no field does
struct ControllerKind {
    ControllerKind() : superIo(false), embeddedController(false) { }

    bool superIo;
    bool embeddedController;
    UString chip;
    UString chipVendor;
};
ControllerKind controllerKind(const UByteArray & code);
UINT8 controllerKindType(const ControllerKind & kind, const UINT8 otherwise);
ItemInfo controllerKindInfo(const ControllerKind & kind);

// The date the compiler left in the code, or an empty string
UString controllerCompileDate(const UByteArray & code);

// Adds the kind, the chip and the compile date to an item. Its type stays as it is when no text tells the kind
void describeControllerCode(const UByteArray & code, ControllerFirmwareInfo & item);

// Verifies a little-endian RSA signature with the exponent 10001h. Those with a 2048-bit key are made with PKCS#1
// v1.5 and SHA256, those with a 3072-bit one with PSS and SHA384
bool controllerSignatureValid(const std::string & key, const std::string & signature, const UByteArray & data);

// Verifies an RSA signature with the highest byte first, made with PSS and SHA256
bool controllerPssSignatureValid(const std::string & key, const UINT32 exponent, const std::string & signature,
                                 const UByteArray & data);

// The sum of the bytes, which some vendors use as a checksum
UINT32 sumOfBytes(const UByteArray & data);

#endif // CONTROLLER_FIRMWARE_H
