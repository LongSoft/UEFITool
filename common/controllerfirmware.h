/* controllerfirmware.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The layouts of embedded controller firmware that vendors keep next to the BIOS. The controller reads it from the
 flash itself, so no file system holds it and only its own headers tell where it starts and ends.
 */

#ifndef CONTROLLERFIRMWARE_H
#define CONTROLLERFIRMWARE_H

#include <string>
#include <vector>

#include "basetypes.h"
#include "messages.h"
#include "ubytearray.h"
#include "ustring.h"

#define RSA_EXPONENT 0x10001

// Make sure we use right packing rules
#pragma pack(push, 1)

// Every block of HP controller firmware starts with this signature and a type, which decides the layout
#define HP_CONTROLLER_SIGNATURE   0x16788761UL
#define HP_CONTROLLER_TYPE_LOADER 0x0000CCCCUL

// The loader of the newest type stands in front of the signed block it starts, and has no signature itself
typedef struct HP_CONTROLLER_LOADER_HEADER_ {
    UINT32 Signature;
    UINT32 Type;
    UINT32 Unknown[2];
    UINT32 LoadAddress;
    UINT32 EntryPoint;
    UINT32 CodeSize;
    UINT32 Unknown2[9];
} HP_CONTROLLER_LOADER_HEADER;

// The load table of a signed block. Behind the code follow a small block and data, and the three sizes together
// with the header's give the size of the whole block
typedef struct HP_CONTROLLER_LOAD_TABLE_ {
    UINT32 Version;
    UINT32 LoadAddress;
    UINT32 EntryPoint;
    UINT32 CodeSize;
    UINT32 SmallBlockSize;
    UINT32 DataSize;
} HP_CONTROLLER_LOAD_TABLE;

// Four HSS public keys (RFC 8554) stand in the header of the newest type
#define HP_CONTROLLER_HSS_KEY_OFFSET 0x18E
#define HP_CONTROLLER_HSS_KEY_SIZE   60
#define HP_CONTROLLER_HSS_KEY_COUNT  4

// The parts the firmware loads later, a trace dictionary among them, follow the signed block or lie in its code
// area. The tags are stored backwards, and most have the top bit of their first letter set
#define HP_CONTROLLER_PARTS_SIGNATURE 0x4C4F4144UL // "LOAD", stored as "DAOL"
#define HP_CONTROLLER_PARTS_MAX_COUNT 64

typedef struct HP_CONTROLLER_PARTS_HEADER_ {
    UINT32 Signature;
    UINT32 Count;
} HP_CONTROLLER_PARTS_HEADER;

// Each part starts with its own header, and the offset counts from the start of the parts
typedef struct HP_CONTROLLER_PART_HEADER_ {
    UINT32 Tag;
    UINT32 Offset;
    UINT32 Size;
} HP_CONTROLLER_PART_HEADER;

// Keyboard controller firmware, most of it made by Insyde. The second ID comes with any value in its top byte
#define KEYBOARD_CONTROLLER_SIGNATURE  0x00001678UL
#define KEYBOARD_CONTROLLER_SIGNATURE2 0x00008761UL
#define KEYBOARD_CONTROLLER_SIGNATURE2_MASK 0x00FFFFFFUL
#define KEYBOARD_CONTROLLER_PROJECT    12 // "$ML0W.02.ML$"

typedef struct KEYBOARD_CONTROLLER_HEADER_ {
    UINT32 Signature;
    UINT32 Flags;
    UINT8 Unknown[16];
    UINT32 CodeWords; // Size of the code in 16-bit words
    UINT8 Unknown2[36];
    UINT32 HeaderChecksum; // Sum of the bytes in front of it
    UINT32 CodeChecksum;   // Sum of the bytes of the code
    UINT8 Unknown3[8];
    char Project[16];
    char Version[160];
} KEYBOARD_CONTROLLER_HEADER;

// The second block of Insyde's firmware. Its code has a checksum, and keyboard tables without one stand behind it
#define INSYDE_KEYBOARD_SIGNATURE       0x00004E49UL // IN
#define INSYDE_KEYBOARD_MAX_TABLES_SIZE 0x1000
#define INSYDE_KEYBOARD_BLANK_SIZE      0x200 // The tables end in front of as many blank bytes

typedef struct INSYDE_KEYBOARD_HEADER_ {
    UINT32 Signature;
    UINT32 Unknown;
    UINT16 Unknown2; // 0 in all the firmware known, as the next two are 1 and 4
    UINT32 Size;     // The bytes behind the second field up to here sum to zero
    UINT16 Unknown3;
    UINT16 Unknown4;
    UINT16 Unknown5;
    UINT16 Unknown6;
} INSYDE_KEYBOARD_HEADER;

// The IMC is the controller in AMD's older chipsets. Its firmware has a marker, then a text with the chip,
// the date and the revision, and the sum of all its bytes is zero
#define AMD_IMC_SIGNATURE     0x444D415FUL // _AMD, the first bytes of the marker
#define AMD_IMC_MARKER        "_AMD_IMC_C"
#define AMD_IMC_MARKER_OFFSET 0x2000
#define AMD_IMC_TEXT_OFFSET   0x200C
#define AMD_IMC_SIZE          0x10000

// Firmware of the USB controller in AMD's older chipsets is this part, on newer ones with another part in front,
// which has no size of its own
#define AMD_XHCI_SIGNATURE       0xC36E0469UL // At the offset the header states, and C96Fh behind it
#define AMD_XHCI_SIGNATURE2      0xC96F
#define AMD_XHCI_HEADER_MAGIC    0x55AA
#define AMD_XHCI_OFFSET          0x0E
#define AMD_XHCI_OFFSET2         0x18
#define AMD_XHCI_FIRST_PART      0x00F80780UL
#define AMD_XHCI_FIRST_PART_SIZE 0x8000
#define AMD_XHCI_PARTS_OFFSET    (AMD_XHCI_FIRST_PART_SIZE + AMD_XHCI_OFFSET)
#define AMD_XHCI_PARTS_OFFSET2   (AMD_XHCI_FIRST_PART_SIZE + AMD_XHCI_OFFSET2)

typedef struct AMD_XHCI_HEADER_ {
    UINT16 Magic;
    UINT16 SignatureOffset;
    UINT16 Unknown[2];
    UINT16 CodeSize; // Of what follows 10h bytes behind the signature
    UINT16 Unknown2[2];
} AMD_XHCI_HEADER;

// Firmware of AMD's desktop chipsets, which has one of two sizes. The checksum is the sum of the bytes of the code
#define AMD_PROMONTORY_SIGNATURE  0x5F54505FUL // _PT_
#define AMD_PROMONTORY_SIZE       0x1C00C
#define AMD_PROMONTORY_CODE_SIZE  0x1C000
#define AMD_PROMONTORY_SIZE2      0x2004C
#define AMD_PROMONTORY_CODE_SIZE2 0x20000

typedef struct AMD_PROMONTORY_HEADER_ {
    UINT32 Signature;
    UINT32 Size;
    UINT32 Checksum;
    UINT8 Unknown[0x80]; // The checksum covers the code from here on
    UINT8 Date[3];       // BCD, the year first
    UINT8 Unknown2[4];
    char Chip[5]; // "3306B_FW"
    char ChipSuffix[3];
} AMD_PROMONTORY_HEADER;

// The parts of the firmware of ASUS's controllers. Each has the same header, but another check behind its data
#define ASUS_CONTROLLER_SIGNED       0x524C544BUL // KTLR
#define ASUS_CONTROLLER_CHECKSUM     0x33353936UL // 6953
#define ASUS_CONTROLLER_HASHED       0x31313935UL // 5911
#define ASUS_CONTROLLER_MIN_SIZE     0x1000
#define ASUS_CONTROLLER_MAX_SIZE     0x100000
#define ASUS_CONTROLLER_LOAD_ADDRESS 0x20000000UL // All of them load into the first megabyte from here on

typedef struct ASUS_CONTROLLER_HEADER_ {
    UINT32 Signature;
    UINT32 LoadAddress;
    UINT16 HeaderSize;
    UINT16 Zero;
    UINT32 DataSize;
    UINT32 Flags;
    UINT8 VersionMajor; // All of the version is FFh when there is none
    UINT8 VersionMinor;
    UINT16 VersionRevision;
    UINT32 VersionBuild;
    UINT32 Unknown;
} ASUS_CONTROLLER_HEADER;

// What follows the data of the signed part: the hash of the header and the data, an RSA key and an RSASSA-PSS
// signature of the same range, all big-endian
#define ASUS_CONTROLLER_TRAILER_SIGNATURE 0x6907
#define ASUS_CONTROLLER_TRAILER_HASH      0x10
#define ASUS_CONTROLLER_TRAILER_KEY       0x02
#define ASUS_CONTROLLER_TRAILER_SIGNED    0x20

typedef struct ASUS_CONTROLLER_TRAILER_ {
    UINT16 Signature;
    UINT16 Size;
    UINT16 HashType;
    UINT16 HashSize;
    UINT8 Hash[SHA256_HASH_SIZE];
    UINT16 KeyType;
    UINT16 KeySize;
    UINT8 KeyHeader[9];
    UINT8 Modulus[0x100];
    UINT8 ExponentHeader[2];
    UINT8 Exponent[3];
    UINT16 SignatureType;
    UINT16 SignatureSize;
    UINT8 SignatureBytes[0x100];
} ASUS_CONTROLLER_TRAILER;

// Huawei laptops have a table and one or two copies of the firmware behind it, each with a header
#define HUAWEI_AREA_SIGNATURE    0x726100E1UL                       // The first bytes of the one below
#define HUAWEI_AREA_SIGNATURE2   "\xE1\x00\x61\x72\x65\x61\x20\x01" // area
#define HUAWEI_AREA_SIZE         0x1000
#define HUAWEI_IMAGE_SIGNATURE   0x6D6900E1UL
#define HUAWEI_IMAGE_SIGNATURE2  "\xE1\x00\x69\x6D\x61\x67\x65\x01" // image
#define HUAWEI_SIGNATURE_SIZE    8
#define HUAWEI_FIRMWARE_MIN_SIZE 0x10000
#define HUAWEI_FIRMWARE_MAX_SIZE 0x100000

typedef struct HUAWEI_AREA_TABLE_ {
    char Signature[HUAWEI_SIGNATURE_SIZE];
    UINT8 Reserved[0x20];
    UINT32 Unknown[2];
    UINT32 CopyDistance; // Between the starts of the two copies
    UINT32 Unknown2[4];
    UINT8 Hash[SHA256_HASH_SIZE]; // Covers the table up to here
} HUAWEI_AREA_TABLE;

// Both checks are RSASSA-PSS signatures when the header has an exponent for them, and SHA256 hashes otherwise. The
// second one covers what is between its key and the end of the header, so also the key of the first one
typedef struct HUAWEI_FIRMWARE_HEADER_ {
    char Signature[HUAWEI_SIGNATURE_SIZE];
    UINT8 Reserved[0x20];
    UINT32 Size;                // Of everything behind this field
    UINT8 FirmwareCheck[0x200]; // Covers everything behind this field
    UINT8 HeaderCheck[0x280];
    UINT8 HeaderKey[0x180];
    UINT8 HeaderExponent[4]; // Both keys and exponents are big-endian
    UINT8 Unknown[0x88];
    UINT8 FirmwareKey[0x180];
    UINT8 FirmwareExponent[4];
} HUAWEI_FIRMWARE_HEADER;

// Restore previous packing rules
#pragma pack(pop)

// What an item of controller firmware shows besides its bytes
struct CONTROLLER_FIRMWARE_INFO {
    UINT8 subtype = 0;
    UString name;
    UString text;
    UString info; // Every line ends with a line break, here and in the next two
    UString keys; // Keys and signatures, which only the security information lists
    UString checks;
    UINT32 headerSize = 0;
    UINT32 tailSize = 0;
    std::string publicKey;                       // An RSA key that other checks may need
    std::vector<MessageText> errors;             // Messages for the item, behind its name
};

// Where controller firmware was found
struct CONTROLLER_FIRMWARE_PLACE {
    UINT32 offset;
    UINT32 size;
};

// Whether controller firmware can be found by this value. The raw area search asks this at every offset, so it has
// to be quick
inline bool isControllerFirmwareValue(const UINT32 value)
{
    switch (value) {
        case HP_CONTROLLER_SIGNATURE:
        case HP_CONTROLLER_PARTS_SIGNATURE:
        case KEYBOARD_CONTROLLER_SIGNATURE:
        case INSYDE_KEYBOARD_SIGNATURE:
        case AMD_IMC_SIGNATURE:
        case AMD_XHCI_SIGNATURE:
        case AMD_PROMONTORY_SIGNATURE:
        case ASUS_CONTROLLER_SIGNED:
        case ASUS_CONTROLLER_CHECKSUM:
        case ASUS_CONTROLLER_HASHED:
        case HUAWEI_AREA_SIGNATURE:
        case HUAWEI_IMAGE_SIGNATURE:         return true;
        default: return (value & KEYBOARD_CONTROLLER_SIGNATURE2_MASK) == KEYBOARD_CONTROLLER_SIGNATURE2;
    }
}

// Whether the value at the given offset belongs to controller firmware that fits into the data behind the start of
// the search
bool findControllerFirmware(const UByteArray & data, const UINT32 searchStart, const UINT32 offset,
                            const UINT32 value, CONTROLLER_FIRMWARE_PLACE & place);

#endif // CONTROLLERFIRMWARE_H
