/* ami_bios_guard_package.h

 Copyright (c) 2027, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The layout of AMI's update packages for BIOS Guard, and their parser.
 */

#ifndef AMI_BIOS_GUARD_PACKAGE_H
#define AMI_BIOS_GUARD_PACKAGE_H

#include "../../basetypes.h"
#include "../../messages.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;

// The messages about AMI BIOS Guard packages
namespace AmiPackageMessages {
enum AmiPackageMessage {
    DoesNotFit = MessageFormats::AmiPackage + 1,
    HeaderChecksumInvalid = MessageFormats::AmiPackage + 2,
    BlockSignatureInvalid = MessageFormats::AmiPackage + 3,
    SignatureInvalid = MessageFormats::AmiPackage + 4,
};
}

// Make sure we use right packing rules
#pragma pack(push, 1)

#define AMI_BIOS_GUARD_PACKAGE_SIGNATURE "_AMIPFAT"

// The list follows as text, a line for each part: its flags, the option of the flash tool for it, the number of
// its blocks and its name. The blocks of all parts follow in the order of the list
typedef struct AMI_BIOS_GUARD_PACKAGE_HEADER_ {
    LE_UINT32 HeaderSize; // With the list
    LE_UINT32 Checksum;
    CHAR8 Signature[8];
    UINT8 Unknown; // 04h, 61h, 62h or 63h
} AMI_BIOS_GUARD_PACKAGE_HEADER;

// Restore previous packing rules
#pragma pack(pop)

// The first line of the list. The letters II and four hexadecimal digits for each part can stand behind it
#define AMI_BIOS_GUARD_PACKAGE_TITLE "AMI_BIOS_GUARD_FLASH_CONFIGURATIONS"
#define AMI_BIOS_GUARD_PACKAGE_INDEX "II"

#define AMI_BIOS_GUARD_PART_BACKUP 0x8U

// What the sum of the header's bytes behind the checksum starts with
#define AMI_BIOS_GUARD_PACKAGE_CHECKSUM_START 0x1F31U

// Real packages have lists of about 1 KB with up to 32 parts
#define AMI_BIOS_GUARD_PACKAGE_MAX_HEADER_SIZE 0x10000
#define AMI_BIOS_GUARD_PACKAGE_MAX_PARTS       256
// Real packages have up to 134 blocks. Each signature takes an RSA operation
#define AMI_BIOS_GUARD_PACKAGE_MAX_VERIFIED_BLOCKS 1024

// Adds the item of a package with its parts to the tree. Returns U_INVALID_PARAMETER and adds no item if the file
// isn't a package, and also if it is one that is cut off or broken, which gets a message
USTATUS parseAmiBiosGuardPackage(ParserContext & context, const UByteArray & file, UModelIndex & index);

#endif // AMI_BIOS_GUARD_PACKAGE_H
