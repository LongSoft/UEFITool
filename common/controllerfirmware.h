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

// SMSC controller firmware starts with the name stored backwards, "CSMS". The payload length counts blocks of 64
// bytes, and a signature made with the key of the header follows the payload
#define SMSC_CONTROLLER_SIGNATURE          0x534D5343UL // "SMSC", stored as "CSMS"
#define SMSC_CONTROLLER_PAYLOAD_BLOCK_SIZE 64
#define SMSC_CONTROLLER_KEY_SIZE           0x100

typedef struct SMSC_CONTROLLER_HEADER_ {
    UINT32 Signature;
    UINT8 Version;
    UINT8 Flags[3];
    UINT32 LoadAddress;
    UINT32 EntryPoint;
    UINT16 PayloadBlocks;
    UINT16 Unknown;
    UINT32 PayloadOffset;
    UINT32 Unknown2[2];
    UINT32 Exponent;
    UINT32 Unknown3[3];
    UINT8 Modulus[SMSC_CONTROLLER_KEY_SIZE];
    UINT32 Unknown4[4];
    UINT8 HeaderSignature[SMSC_CONTROLLER_KEY_SIZE];
} SMSC_CONTROLLER_HEADER;

// SMSC keyboard controller firmware of older laptops has only the size and the byte sum of its code in front of
// it, so it is found by the start of the code. HP's has a loader and the main firmware, each with a size and a
// sum. Samsung's has them for its start code alone, and takes 64 KB
#define SMSC_KEYBOARD_CODE_OFFSET 4
#define SMSC_KEYBOARD_LOADER      0x0010FF02UL
#define SMSC_KEYBOARD_LOADER2     0x7F0C0012UL
#define SMSC_KEYBOARD_MAIN        0x025E0002UL
#define SMSC_KEYBOARD_SAMSUNG     0x126F8175UL

#define SMSC_KEYBOARD_LOADER_SIZE          0x7FC
#define SMSC_KEYBOARD_LOADER2_SIZE         0x73
#define SMSC_KEYBOARD_MAIN_MIN_SIZE        0xF000
#define SMSC_KEYBOARD_MAIN_VECTORS         5 // Of 8 bytes, from the fourth byte of the code on
#define SMSC_KEYBOARD_SAMSUNG_SIZE         0x10000
#define SMSC_KEYBOARD_SAMSUNG_MAX_CODESIZE 0x800

typedef struct SMSC_KEYBOARD_HEADER_ {
    UINT16 CodeSize;
    UINT16 CodeChecksum;
    UINT8 Code[SMSC_KEYBOARD_MAIN_VECTORS * 8 + 3]; // Its start
} SMSC_KEYBOARD_HEADER;

// Microchip bought SMSC, and its firmware starts with the same fields. What follows them and the code depends on
// the version and the place of the code: a checksum, or hashes of the header and the code, some with ECDSA
// signatures. The hash of encrypted code also covers a public key behind it
#define MICROCHIP_CONTROLLER_SIGNATURE 0x4D434850UL // PHCM
#define MICROCHIP_FLAG_ENCRYPTED       0x80         // In the second byte of the flags
#define MICROCHIP_FLAG_UNKNOWN_HASHES  0x40

typedef struct MICROCHIP_CONTROLLER_HEADER_ {
    UINT32 Signature;
    UINT8 Version;
    UINT8 Flags[3];
    UINT32 LoadAddress;
    UINT32 EntryPoint;
    UINT16 CodeBlocks; // Of 64 bytes, or of 128 from version 2 on
    UINT16 Unknown;
    UINT32 CodeOffset;
} MICROCHIP_CONTROLLER_HEADER;

// ITE controller firmware has a marker behind the reset vector of its 8051 code, or behind the jump table of newer
// firmware. Most of it has its name there too
#define ITE_MARKER_SIGNATURE       0xA5A5A5A5UL
#define ITE_MARKER_OFFSET          0x40
#define ITE_MARKER_OFFSET2         0x80 // Behind the jump table
#define ITE_NAME_SIZE              32
#define ITE_JUMP_TABLE_ENTRY_START 0x48 // The first byte of every entry
#define ITE_JUMP_TABLE_MIN_ENTRIES 8

typedef struct ITE_MARKER_ {
    UINT32 Signature;
    UINT16 Signature2; // Two more of the same bytes
    UINT16 Unknown;
    UINT16 Signature3; // 1285h or 3087h
    UINT16 Unknown2;
    UINT8 Signature4; // AAh
    UINT8 Unknown3;
    UINT16 Signature5; // 5555h
} ITE_MARKER;

// The header of newer firmware behind the name. With a code offset of 0 a signature follows the code of this
// firmware. The header of a loader has the offset of the code it loads instead, which is where the loader ends
#define ITE_CODE_HEADER_SIGNATURE 0x5AA5C33CUL
#define ITE_CODE_HEADER_OFFSET    (sizeof(ITE_MARKER) + ITE_NAME_SIZE) // From the start of the marker

typedef struct ITE_CODE_HEADER_ {
    UINT32 Signature;
    UINT32 Type; // 2 for an RSA-4096 signature, otherwise it is an RSA-2048 one
    UINT32 CodeOffset;
    UINT32 CodeSize;
    UINT32 SignatureSize; // The offset of the signature in the header of a loader
} ITE_CODE_HEADER;

// Older firmware doesn't state its size. The controller maps its code in banks of this size
#define ITE_BANK_SIZE 0x8000

// ENE controller firmware is 8051 code too, with a header at a fixed place in its boot code. The firmware of one
// controller has its name at the start instead of the chip family in the header
#define ENE_HEADER_SIGNATURE 0x0000FFFFUL
#define ENE_HEADER_OFFSET    0xF80
#define ENE_HARU_NAME        "ENE Haru"

typedef struct ENE_HARU_HEADER_ {
    UINT8 Code[4];
    UINT8 Date[4]; // BCD, the year in the first two bytes
    char Name[8];
} ENE_HARU_HEADER;

typedef struct ENE_HEADER_ {
    UINT32 Signature;
    UINT8 Version; // BCD
    UINT8 Date[4]; // BCD, the year in the first two bytes
    char ChipFamily[4];
} ENE_HEADER;

#define ENE_SIZE       0x20000
#define ENE_SIZE_LARGE 0x28000 // Of every family but 905x

// MSI signs the firmware of the larger size, and keeps the key in a file of the image
#define MSI_ENE_SIGNED_SIZE      0x27C00
#define MSI_ENE_SIGNATURE_OFFSET 0x27F00
#define MSI_ENE_SIGNATURE_SIZE   0x100
#define MSI_ENE_KEY_OFFSET       0x74 // From the start of the file

// Keyboard controller firmware, most of it made by Insyde. The second ID comes with any value in its top byte
#define KEYBOARD_CONTROLLER_SIGNATURE  0x00001678UL
#define KEYBOARD_CONTROLLER_SIGNATURE2 0x00008761UL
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

// Cypress USB-C controller firmware: the ID of the chip, then the rows of its flash, each between line breaks
#define CYPRESS_ROW_START     0x003A0A0DUL // A line break and a colon, the first array comes in the top byte
#define CYPRESS_MAX_ROW_SIZE  0x200
#define CYPRESS_MIN_ROW_COUNT 2

typedef struct CYPRESS_FIRMWARE_HEADER_ {
    UINT8 SiliconId[4];
    UINT8 Zero[2];
} CYPRESS_FIRMWARE_HEADER;

typedef struct CYPRESS_ROW_HEADER_ {
    UINT8 Start[3];
    UINT8 Array; // The sum of the bytes from here to the checksum behind the data is zero
    UINT8 Number[2];
    UINT8 Size[2];
} CYPRESS_ROW_HEADER;

// Infineon bought Cypress. Its USB-C controller firmware has the address it starts at in front and a footer some
// way behind it. In a flash image of the controller the footers of its two firmwares stand at the end
#define INFINEON_FIRMWARE_SIGNATURE  0x00034946UL // FI
#define INFINEON_FIRMWARE_SIGNATURE2 0x05000600UL
#define INFINEON_FIRMWARE_MAX_SIZE   0x40000
#define INFINEON_FOOTER_SIGNATURE    0x4946

typedef struct INFINEON_FIRMWARE_HEADER_ {
    UINT32 Signature;
    UINT32 Signature2;
    UINT32 Unknown[8];
    UINT32 Signature3; // CSDP
    UINT32 Unknown2[2];
    char Vendor[20];
} INFINEON_FIRMWARE_HEADER;

typedef struct INFINEON_FIRMWARE_FOOTER_ {
    UINT32 CodeStart;
    UINT32 CodeSize;
    UINT32 Unknown;
    UINT32 Start;
    UINT32 Size;
    UINT32 Index;
    UINT8 Unknown2[62];
    UINT16 Signature;
    UINT32 Unknown3;
} INFINEON_FIRMWARE_FOOTER;

#define INFINEON_FLASH_FIRST_FOOTER  0x80 // From the end of the flash
#define INFINEON_FLASH_SECOND_FOOTER 0x180

// Firmware of Texas Instruments' USB-C controllers is one block of code, or for newer controllers a chain of
// blocks the last of which is the configuration. The configuration also comes alone, with a header of its own
#define TI_FIRMWARE_SIGNATURE       0xACE00001UL
#define TI_FIRMWARE_SIGNATURE2      0xFFFFFFFEUL
#define TI_FIRMWARE_MIN_CODE_OFFSET 0x80
#define TI_FIRMWARE_MAX_CODE_OFFSET 0x10000
#define TI_FIRMWARE_MIN_CODE_SIZE   0x100
#define TI_FIRMWARE_MAX_CODE_SIZE   0x100000
#define TI_BLOCKS_SIGNATURE         0xACEF0003UL
#define TI_MAX_BLOCKS               64 // Real firmware has 11 and the configuration
#define TI_CONFIGURATION_SIGNATURE  0xACEA0003UL
#define TI_CONFIGURATION_SIZE       0x800

typedef struct TI_FIRMWARE_HEADER_ {
    UINT32 Signature;
    UINT32 Signature2;
    UINT32 CodeOffset;
    UINT32 CodeSize;
    UINT32 Unknown[9];
    UINT32 Version;
} TI_FIRMWARE_HEADER;

typedef struct TI_BLOCK_HEADER_ {
    UINT16 Number;
    UINT16 Size;
    UINT16 Timeout;
    UINT16 Address;
} TI_BLOCK_HEADER;

// The first block of a chain. Its number is how many blocks of data follow, and the hash covers the rest of it
typedef struct TI_BLOCKS_HEADER_ {
    UINT32 Signature;
    TI_BLOCK_HEADER Block;
    UINT8 Hash[SHA256_HASH_SIZE];
} TI_BLOCKS_HEADER;

// The start of the data of a configuration block. The hash covers the data from the signature on
typedef struct TI_CONFIGURATION_ {
    UINT32 Zero;
    UINT8 Hash[SHA256_HASH_SIZE];
    UINT32 Signature;
    UINT16 Unknown;
    UINT16 UsbVendorId;
    UINT16 UsbProductId;
} TI_CONFIGURATION;

// A configuration alone, with a hash of the whole block behind it
typedef struct TI_CONFIGURATION_HEADER_ {
    UINT32 Signature;
    TI_BLOCK_HEADER Block;
    TI_CONFIGURATION Configuration;
} TI_CONFIGURATION_HEADER;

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

// Firmware of Parade's USB4 retimers. The code starts as the compiler starts every program of the controller, so
// the texts behind it tell it apart
#define PARADE_TEXT_SIGNATURE 0x1F01AA55UL
#define PARADE_TEXT_OFFSET    0x7000
#define PARADE_FIRMWARE_SIZE  0xE000
#define PARADE_CODE_START     "\x78\xFF\xE4\xF6\xD8\xFD\x90\x08"

typedef struct PARADE_TEXTS_ {
    UINT32 Signature;
    char Customer[0x14]; // The texts end with a zero byte
    char Vendor[7];      // PAR
    char Loader[0x1E];
    char Project[0x43]; // Starts with the name of the chip
} PARADE_TEXTS;

// Nuvoton's controllers load their firmware by this header. The checksums are optional, and the first one is
// needed to tell the first type apart
#define NUVOTON_SIGNATURE      0x2A3B4D5EUL
#define NUVOTON_TYPE_CHECKED   0xAB1E
#define NUVOTON_TYPE_UNCHECKED 0x54E1
#define NUVOTON_MIN_CODE_SIZE  0x1000

typedef struct NUVOTON_HEADER_ {
    UINT32 Signature;
    UINT16 Type;
    UINT8 SpiClock;
    UINT8 ReadMode;
    UINT8 UseChecksums;
    UINT32 LoadAddress;
    UINT32 EntryPoint;
    UINT32 CheckedStart; // The first and the last byte the checksum covers, from the end of the header on
    UINT32 CheckedEnd;
    UINT32 CodeSize;
    UINT8 Reserved[0x1B];
    UINT32 HeaderChecksum; // Covers the header up to here
    UINT32 CodeChecksum;
} NUVOTON_HEADER;

// Newer controllers have a header with another layout, of one of two sizes. What follows these fields isn't known
#define NUVOTON_VERSION_SMALL     0xB09
#define NUVOTON_HEADER_SIZE_SMALL 0xC0
#define NUVOTON_VERSION_LARGE     0xB0C
#define NUVOTON_HEADER_SIZE_LARGE 0x120

typedef struct NUVOTON_HEADER2_ {
    UINT32 Signature;
    UINT32 Version;
    UINT32 LoadAddress;
    UINT32 EntryPoint;
    UINT32 CodeSize;
} NUVOTON_HEADER2;

// Controller firmware made with ChromeOS's sources has its version at this place of the code
#define CHROME_EC_VERSION_OFFSET     0x140
#define CHROME_EC_VERSION_SIGNATURE  0xCE778899UL
#define CHROME_EC_VERSION_SIGNATURE2 0xCEAABBDDUL

typedef struct CHROME_EC_VERSION_ {
    UINT32 Signature;
    char Version[32];
    UINT32 Size;
    UINT32 Unknown;
    UINT32 Signature2;
} CHROME_EC_VERSION;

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

// An item in the body of controller firmware
struct CONTROLLER_FIRMWARE_PART {
    UINT32 offset;
    UINT32 size;
    UString name;
    UString text;
    UString info;
};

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
    bool checkedLater = false;                   // The key stands elsewhere in the image, which isn't parsed yet
    std::vector<MessageText> errors;             // Messages for the item, behind its name
    std::vector<CONTROLLER_FIRMWARE_PART> parts; // In the order of their offsets, with paddings added between them
};

// Firmware without a stated size is searched for the next item from here on, as its start can look like another
#define CONTROLLER_FIRMWARE_MIN_SIZE 0x100

// Firmware of other chips can be compiled into the code of firmware that doesn't state its size. Only what starts
// at a multiple of this size, from the start of the first one, stands behind it
#define CONTROLLER_FIRMWARE_ALIGNMENT        0x1000
#define CONTROLLER_FIRMWARE_MAX_INNER_BLOCKS 16

// Where controller firmware was found, with a size of 0 for firmware that doesn't state it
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
        case SMSC_CONTROLLER_SIGNATURE:
        case SMSC_KEYBOARD_LOADER:
        case SMSC_KEYBOARD_LOADER2:
        case SMSC_KEYBOARD_MAIN:
        case SMSC_KEYBOARD_SAMSUNG:
        case MICROCHIP_CONTROLLER_SIGNATURE:
        case ITE_MARKER_SIGNATURE:
        case ENE_HEADER_SIGNATURE:
        case KEYBOARD_CONTROLLER_SIGNATURE:
        case INSYDE_KEYBOARD_SIGNATURE:
        case INFINEON_FIRMWARE_SIGNATURE:
        case TI_FIRMWARE_SIGNATURE:
        case TI_BLOCKS_SIGNATURE:
        case TI_CONFIGURATION_SIGNATURE:
        case AMD_IMC_SIGNATURE:
        case AMD_XHCI_SIGNATURE:
        case AMD_PROMONTORY_SIGNATURE:
        case PARADE_TEXT_SIGNATURE:
        case NUVOTON_SIGNATURE:
        case ASUS_CONTROLLER_SIGNED:
        case ASUS_CONTROLLER_CHECKSUM:
        case ASUS_CONTROLLER_HASHED:
        case HUAWEI_AREA_SIGNATURE:
        case HUAWEI_IMAGE_SIGNATURE:         return true;
        default:
            return (value & 0x00FFFFFF) == KEYBOARD_CONTROLLER_SIGNATURE2
                || (value & 0x00FFFFFF) == CYPRESS_ROW_START;
    }
}

// Whether the value at the given offset belongs to controller firmware that fits into the data behind the start of
// the search
bool findControllerFirmware(const UByteArray & data, const UINT32 searchStart, const UINT32 offset,
                            const UINT32 value, CONTROLLER_FIRMWARE_PLACE & place);

// The size of firmware that doesn't state it, up to the first blank bank or the given end
UINT32 controllerFirmwareOpenSize(const UByteArray & data, const UINT32 offset, const UINT32 end);

// Checks a little-endian RSA signature with the exponent 10001h. Those with a 2048-bit key are made with PKCS#1
// v1.5 and SHA256, those with a 3072-bit one with PSS and SHA384
bool controllerSignatureValid(const std::string & key, const std::string & signature, const UByteArray & data);

#endif // CONTROLLERFIRMWARE_H
