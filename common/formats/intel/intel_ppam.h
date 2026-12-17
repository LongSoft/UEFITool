/* intel_ppam.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Intel's PPAM, a monitor in SMM that reports which resources SMM code can reach, and its manifest.
 */

#ifndef INTEL_PPAM_H
#define INTEL_PPAM_H

#include "../../basetypes.h"
#include "../../messagenumbers.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;

// The files of the module and of its manifest, each with the data in a raw section
extern const UByteArray INTEL_PPAM_MODULE_FILE_GUID;   // 943D4107-5D78-4233-A382-6260062C554C
extern const UByteArray INTEL_PPAM_MANIFEST_FILE_GUID; // 6C8FAEE0-6521-477A-83BF-0D6598DD28A2
// The vendor of Intel's modules, in the module and in the manifest
extern const UByteArray INTEL_PPAM_VENDOR_GUID; // 5AAEA57D-1C7E-48EE-8EDB-5D2831F78CEE

namespace PpamMessages {
enum PpamMessage {
    ModuleHashInvalid = MessageFormats::Ppam + 1,
    SignatureInvalid = MessageFormats::Ppam + 2,
    DebugSigned = MessageFormats::Ppam + 3,
};
}

// Make sure we use right packing rules
#pragma pack(push, 1)

// The start of the module, which the processor reads when it starts it. Zeros fill it up to the software header
typedef struct INTEL_PPAM_HARDWARE_HEADER_ {
    LE_UINT32 Revision;
    LE_UINT32 Features;
    LE_UINT32 GdtrLimit;
    LE_UINT32 GdtrBaseOffset;
    LE_UINT32 CsSelector;
    LE_UINT32 EipOffset; // The entry point
    LE_UINT32 EspOffset;
    LE_UINT32 Cr3Offset;
} INTEL_PPAM_HARDWARE_HEADER;

#define INTEL_PPAM_SOFTWARE_HEADER_OFFSET 0x800
#define INTEL_PPAM_HEADER_SIZE            0x1000 // Of both headers; the code and data of the module follow

// The part of the header the module reads itself
typedef struct INTEL_PPAM_SOFTWARE_HEADER_ {
    UINT8 SpecVersionMajor;
    UINT8 SpecVersionMinor;
    LE_UINT16 Reserved;
    LE_UINT32 StaticImageSize; // The size of the module
    LE_UINT32 PerProcessorMemorySize;
    LE_UINT32 AdditionalMemorySize;
    LE_UINT32 Features;
    LE_UINT32 Reserved1;
    LE_UINT32 Reserved2;
    LE_UINT32 Reserved3;
    EFI_GUID Identifier;
    LE_UINT64 PhysicalResources; // Bits of the kinds of resources it can report
    LE_UINT64 MetaResources;
    EFI_GUID Vendor; // From spec version 1.1 on, as are the fields behind it
    LE_UINT32 Unknown;
    LE_UINT32 Version; // The version its manifest gives
} INTEL_PPAM_SOFTWARE_HEADER;

// The spec version from which the header holds the vendor and the version of the module
#define INTEL_PPAM_SPEC_VERSION_MAJOR 1
#define INTEL_PPAM_SPEC_VERSION_MINOR 1

// A signed manifest begins with this header, and a PKCS#7 SignedData that holds the manifest follows it
typedef struct INTEL_PPAM_SIGNED_MANIFEST_HEADER_ {
    LE_UINT32 Version;
    LE_UINT32 SignatureOffset; // From the start of the header
    LE_UINT32 SignatureSize;
} INTEL_PPAM_SIGNED_MANIFEST_HEADER;

#define INTEL_PPAM_SIGNED_MANIFEST_VERSION 1

// The fields of the manifest, which its hashes of the module follow
typedef struct INTEL_PPAM_MANIFEST_HEADER_ {
    CHAR8 Name[14]; // PPAM_MANIFEST and a zero
    LE_UINT16 Version;
    EFI_GUID Vendor;
    LE_UINT32 Id; // Tells apart the modules of one vendor
    LE_UINT32 PpamVersion;
    LE_UINT32 Svn;
    LE_UINT16 Flags;
    LE_UINT16 Reserved;
} INTEL_PPAM_MANIFEST_HEADER;

// The hashes of the whole module, of which those that are zero aren't set
typedef struct INTEL_PPAM_MANIFEST_HASHES_ {
    UINT8 Sha1[20];
    UINT8 Sha256[32];
    UINT8 Sha384[48];
    UINT8 Sm3[32];
    UINT8 Reserved[64];
} INTEL_PPAM_MANIFEST_HASHES;

#define INTEL_PPAM_MANIFEST_NAME          "PPAM_MANIFEST"
#define INTEL_PPAM_MANIFEST_PREPRODUCTION 0x1 // The module isn't for production
#define INTEL_PPAM_MANIFEST_DEBUG         0x2 // A debug build
// Intel's keys say in their name what builds they sign, as in "PPAM 1.1 Debug Signer Key" and "PPAM 1.1 Production
// Signer Key"
#define INTEL_PPAM_DEBUG_SIGNER_WORD "Debug"

// Restore previous packing rules
#pragma pack(pop)

// The raw section of the module's file holds a module, and that of the manifest's file a manifest
USTATUS parseIntelPpamModule(ParserContext & context, const UModelIndex & index);
USTATUS parseIntelPpamManifest(ParserContext & context, const UModelIndex & index);
// Each manifest holds the hashes of the module in its volume, and a signed one its signature
void verifyIntelPpamManifests(ParserContext & context);

#endif // INTEL_PPAM_H
