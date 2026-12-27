/* ami_sign_on.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The sign-on of AMI firmware, the two messages its setup shows at start.
 */

#ifndef AMI_SIGN_ON_H
#define AMI_SIGN_ON_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;

// The section that holds the sign-on, in the file A59A0056-3341-44B5-9C9C-6D76F7673817. Sections of other data
// have the GUID too, such as the one with AMI's firmware ID
extern const UByteArray AMI_SIGN_ON_SECTION_GUID; // 2EBE0275-6458-4AF9-91ED-D3F4EDB100AA
// Some images keep it in a section of this GUID instead
extern const UByteArray AMI_SIGN_ON_SECTION_GUID2; // FB1B5133-B3B2-4F14-9675-BEF833BB1440

#define AMI_SIGN_ON_SIGNATURE      "$SGN$"
#define AMI_SIGN_ON_SIGNATURE_SIZE 5
// The setup shows no sign-on of an older version, and no newer one is known
#define AMI_SIGN_ON_VERSION 2

// Make sure we use right packing rules
#pragma pack(push, 1)

// Two messages follow, each with a zero at its end
typedef struct AMI_SIGN_ON_HEADER_ {
    CHAR8 Signature[AMI_SIGN_ON_SIGNATURE_SIZE];
    UINT8 Version;
    LE_UINT16 Reserved;
} AMI_SIGN_ON_HEADER;

// What the setup takes as the vendor's logo. It can follow the messages, also behind some zeros
typedef struct AMI_SIGN_ON_LOGO_ {
    CHAR8 Signature[AMI_SIGN_ON_SIGNATURE_SIZE];
    UINT8 Version;
    LE_UINT32 Formats;
    LE_UINT16 Height; // The largest one, in pixels, like the width
    LE_UINT16 Width;
} AMI_SIGN_ON_LOGO;
#define AMI_SIGN_ON_LOGO_SIGNATURE "$LGO$"
#define AMI_SIGN_ON_LOGO_VERSION   1
#define AMI_SIGN_ON_LOGO_BMP       0x00000001
#define AMI_SIGN_ON_LOGO_JPEG      0x00000002
#define AMI_SIGN_ON_LOGO_GIF       0x00000004
#define AMI_SIGN_ON_LOGO_PCX       0x00000008
#define AMI_SIGN_ON_LOGO_PNG       0x00000010

// Restore previous packing rules
#pragma pack(pop)

// Shows the sign-on in a section of its GUID, and the rest of the section as padding
USTATUS parseAmiSignOn(ParserContext & context, const UModelIndex & index);

#endif // AMI_SIGN_ON_H
