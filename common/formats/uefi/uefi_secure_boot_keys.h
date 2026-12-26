/* uefi_secure_boot_keys.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The keys and hashes of Secure Boot, and certificates in files of their own.
 */

#ifndef UEFI_SECURE_BOOT_KEYS_H
#define UEFI_SECURE_BOOT_KEYS_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"
#include "../../ustring.h"
#include "uefi_section.h"

struct ParserContext;

// Make sure we use right packing rules
#pragma pack(push, 1)

typedef struct EFI_SIGNATURE_LIST_ {
    EFI_GUID SignatureType;
    LE_UINT32 SignatureListSize; // With this header
    LE_UINT32 SignatureHeaderSize;
    LE_UINT32 SignatureSize; // Of each signature, with the GUID of its owner
    // UINT8 SignatureHeader[SignatureHeaderSize];
    // EFI_SIGNATURE_DATA Signatures[];
} EFI_SIGNATURE_LIST;

// In front of the value that a variable gets, when its writer has to prove that it may write it. The length in the
// certificate counts from there on
typedef struct EFI_VARIABLE_AUTHENTICATION_2_ {
    EFI_TIME TimeStamp;
    WIN_CERTIFICATE_UEFI_GUID AuthInfo;
} EFI_VARIABLE_AUTHENTICATION_2;

// Restore previous packing rules
#pragma pack(pop)

#define WIN_CERT_REVISION_2 0x0200

// The most lists that are shown. No image is known to have more than a few dozen
#define MAX_SIGNATURE_LISTS 1024

// A file with the first value of one of the variables, which the firmware writes when Secure Boot is set up
bool isSecureBootKeyFile(const UByteArray & fileGuid);
USTATUS parseSecureBootKeyFile(ParserContext & context, const UByteArray & fileGuid, const UModelIndex & index);
// Adds the lists in the data of a variable, if its name is that of one with keys and the lists fill it
void parseSecureBootKeyVariable(ParserContext & context, const UString & name, const UModelIndex & index);
// Adds the certificate that fills a raw section or a raw file
USTATUS parseCertificateBody(ParserContext & context, const UModelIndex & index);

#endif // UEFI_SECURE_BOOT_KEYS_H
