/* intel_bios_guard.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The signed scripts of Intel's BIOS Guard.
 */

#ifndef INTEL_BIOS_GUARD_H
#define INTEL_BIOS_GUARD_H

#include <string>

#include "../../basetypes.h"
#include "../../bytereader.h"
#include "../../messages.h"
#include "../../records.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;
struct RawAreaSearch;

// The messages about BIOS Guard scripts
namespace BiosGuardMessages {
enum BiosGuardMessage {
    SignatureInvalid = MessageFormats::BiosGuard + 1,
};
}

// Make sure we use right packing rules
#pragma pack(push, 1)

// A script follows the header, then data the script writes, and then the certificate of a signed one
typedef struct BIOS_GUARD_HEADER_ {
    LE_UINT16 VersionMajor;
    LE_UINT16 VersionMinor;
    CHAR8 Platform[16]; // Filled up with zeros
    LE_UINT32 Attributes;
    LE_UINT16 ScriptVersionMajor;
    LE_UINT16 ScriptVersionMinor;
    LE_UINT32 ScriptSize;
    LE_UINT32 DataSize;
    LE_UINT32 BiosSvn;
    LE_UINT32 EcSvn;
    LE_UINT32 VendorInfo;
} BIOS_GUARD_HEADER;
#define BIOS_GUARD_VERSION          0x00000002U // 2.0, as the number the header starts with
#define BIOS_GUARD_ATTRIBUTE_SIGNED 0x00000001U
#define BIOS_GUARD_INSTRUCTION_SIZE sizeof(BIOS_GUARD_INSTRUCTION)
#define BIOS_GUARD_END_INSTRUCTION  0xFF
#define BIOS_GUARD_MAX_SCRIPT_SIZE  0x10000

// What the operands are depends on the number. A jump leads to an instruction by its index in the script
typedef struct BIOS_GUARD_INSTRUCTION_ {
    LE_UINT16 Number;
    UINT8 First;
    UINT8 Second;
    LE_UINT32 Third;
} BIOS_GUARD_INSTRUCTION;

// A modulus follows, little-endian, then an exponent of 4 bytes and the signature, big-endian
typedef struct BIOS_GUARD_CERTIFICATE_HEADER_ {
    LE_UINT32 KeyType;
    LE_UINT32 SignatureType;
} BIOS_GUARD_CERTIFICATE_HEADER;

// Restore previous packing rules
#pragma pack(pop)

// What a script copies in the BIOS region. Both places are offsets in that region
struct BiosGuardCopy {
    UINT32 source;
    UINT32 target;
    UINT32 size;
};

// The SHA-256 of a script without the three numbers that tell what it copies. Returns false if it is too short for
// the instructions that set them
bool biosGuardScriptHash(const UByteArray & script, UByteArray & hash);

// Reads these numbers from a script that has the hash of a known one
bool findBiosGuardCopy(const UByteArray & script, const UByteArray & knownHash, BiosGuardCopy & copy);

// The two ranges of the image that this is about. Returns false if they don't lie in the region, or overlap
bool biosGuardCopiedRanges(const BiosGuardCopy & copy, const UINT32 regionBase, const UINT32 regionSize,
                           COPIED_RANGES_RECORD & ranges);

// The one of the script that copies the boot block and its backup over each other
extern const UByteArray BIOS_GUARD_COPY_SCRIPT_HASH;

// The name of the platform, or an empty string if the field isn't one
std::string biosGuardPlatformName(const BIOS_GUARD_HEADER & header);

// A script with the data that it writes, and its certificate. Update packages are made of such blocks
struct BiosGuardBlock {
    BIOS_GUARD_HEADER header;
    UINT32 dataOffset;      // From the start of the block
    UINT32 certificateSize; // 0 for an unsigned block
    UINT32 size;            // All of it
};

// Returns false if no script begins at the offset, or if the data don't hold all of its block
bool readBiosGuardBlock(const ByteReader & reader, const UINT64 offset, BiosGuardBlock & block);

// Where the script of a block writes its data to, counted from the start of the BIOS region or of the flash. It
// writes the last page first. Returns false if the script doesn't set the first place in the flash and in its data
bool biosGuardBlockAddress(const UByteArray & script, UINT32 & address);

struct BiosGuardSignature {
    UINT8 result;   // One of IntegrityResults
    UINT32 keySize; // In bytes, 0 if the certificate isn't a known one
    UINT16 hashAlgorithm;
    UByteArray modulus; // Big-endian
    UINT32 exponent;
};

// Verifies a script, and the data behind it, with the key in its certificate
BiosGuardSignature checkBiosGuardSignature(const UByteArray & signedData, const UByteArray & certificate);

// The size of the script at the offset, or 0 if there is none. One with its data is a block of an update package,
// and is no item of its own
UINT32 intelBiosGuardScriptSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseIntelBiosGuardScript(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                                  const UModelIndex & parent);

// Verifies the signatures of the scripts found
void verifyIntelBiosGuardScripts(ParserContext & context);

#endif // INTEL_BIOS_GUARD_H
