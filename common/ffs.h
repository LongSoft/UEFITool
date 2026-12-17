/* ffs.h

Copyright (c) 2016, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHWARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.
*/

#ifndef FFS_H
#define FFS_H

#include "basetypes.h"
#include "ubytearray.h"
#include "ustring.h"

// Make sure we use right packing rules
#pragma pack(push, 1)

extern UString guidToUString(const EFI_GUID guid, bool convertToString = true);
extern bool ustringToGuid(const UString & str, EFI_GUID & guid);
extern UString fileTypeToUString(const UINT8 type);
extern UString sectionTypeToUString(const UINT8 type);

// FFS size conversion routines
extern VOID uint32ToUint24(UINT32 size, UINT8* ffsSize);
extern UINT32 uint24ToUint32(const UINT8* ffsSize);

//*****************************************************************************
// UEFI certificates
//*****************************************************************************
// Signed sections, Aptio capsules, volume entries and FMP capsules hold them
#define WIN_CERT_TYPE_EFI_GUID 0x0EF1

typedef struct WIN_CERTIFICATE_ {
    LE_UINT32 Length;
    LE_UINT16 Revision;
    LE_UINT16 CertificateType;
    //UINT8 CertData[];
} WIN_CERTIFICATE;

typedef struct WIN_CERTIFICATE_UEFI_GUID_ {
    WIN_CERTIFICATE Header; // Standard WIN_CERTIFICATE
    EFI_GUID CertType;      // Determines format of CertData
    // UINT8        CertData[]; // Certificate data follows
} WIN_CERTIFICATE_UEFI_GUID;

// WIN_CERTIFICATE_UEFI_GUID.CertType
extern const UByteArray EFI_CERT_TYPE_RSA2048_SHA256_GUID; // A7717414-C616-4977-9420-844712A735BF
extern const UByteArray EFI_CERT_TYPE_RSA3072_SHA384_GUID; // 2F1D5145-AC95-4706-95DD-05B76E0AF02C
extern const UByteArray EFI_CERT_TYPE_RSA4096_SHA384_GUID; // 455C098C-77AA-4FE2-A920-A8DC1239BBBA
extern const UByteArray EFI_CERT_TYPE_PKCS7_GUID;          // 4AAFD29D-68DF-49EE-8AA9-347D375665A7

// WIN_CERTIFICATE_UEFI_GUID.CertData
typedef struct EFI_CERT_BLOCK_RSA2048_SHA256_ {
    EFI_GUID HashType;
    UINT8 PublicKey[256];
    UINT8 Signature[256];
} EFI_CERT_BLOCK_RSA2048_SHA256;
#define RSA2048_SHA256_SECTION_EXPONENT 0x10001 // Of UEFI's RSA2048/SHA256 certificate keys, which store none

extern const UByteArray EFI_HASH_ALGORITHM_SHA256_GUID; // 51AA59DE-FDF2-4EA3-BC63-875FB7842EE9

//*****************************************************************************
// X86 Reset Vector Data
//*****************************************************************************
typedef struct X86_RESET_VECTOR_DATA_ {
    UINT8 ApEntryVector[8]; // Base: 0xffffffd0
    UINT8 Reserved0[8];
    LE_UINT32 PeiCoreEntryPoint; // Base: 0xffffffe0
    UINT8 Reserved1[12];
    UINT8 ResetVector[8];     // Base: 0xfffffff0
    LE_UINT32 ApStartupSegment;  // Base: 0xfffffff8
    LE_UINT32 BootFvBaseAddress; // Base: 0xfffffffc
} X86_RESET_VECTOR_DATA;

// The instructions the reset vector starts with
#define X86_NOP_OPCODE       0x90 // No operation
#define X86_TWO_BYTE_OPCODE  0x0F // The first byte of WBINVD (0F 09), which writes back and empties the caches
#define X86_WBINVD_OPCODE    0x09 // The second byte of WBINVD
#define X86_JMP_NEAR_OPCODE  0xE9 // A jump by a 16-bit distance
#define X86_JMP_SHORT_OPCODE 0xEB // A jump by an 8-bit distance

#define X86_RESET_VECTOR_DATA_UNPOPULATED 0x12345678

// Restore previous packing rules
#pragma pack(pop)

#endif // FFS_H
