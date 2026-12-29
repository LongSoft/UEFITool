/* ami_capsule_header.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The copy of the Aptio capsule header that AMI's firmware keeps in its own image.
 */

#ifndef AMI_CAPSULE_HEADER_H
#define AMI_CAPSULE_HEADER_H

#include <vector>

#include "../../basetypes.h"
#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"
#include "../uefi/uefi_capsule.h"

#pragma pack(push, 1)

// AMI Aptio extended capsule header
typedef struct APTIO_CAPSULE_HEADER_ {
    EFI_CAPSULE_HEADER CapsuleHeader;
    // offset in bytes from the beginning of the capsule header to the start of the capsule volume
    LE_UINT16 RomImageOffset;
    // offset to the table of the module descriptors in the capsule's volume that are included in the signature
    // calculation
    LE_UINT16 RomLayoutOffset;
    //FW_CERTIFICATE   FWCert;
    //ROM_AREA         RomAreaMap[];
} APTIO_CAPSULE_HEADER;

// AMI Aptio signed extended capsule GUID
extern const UByteArray APTIO_SIGNED_CAPSULE_GUID; // 4A3CA68B-7723-48FB-803D-578CC1FEC44D

// AMI's file with the copy of the Aptio capsule header. MSI signs the firmware of its controller with the key in
// it that signs the image
extern const UByteArray MSI_FW_CAPSULE_HEADER_FILE_GUID; // 414D94AD-998D-47D2-BFCD-4E882241DE32

// AMI Aptio unsigned extended capsule GUID
extern const UByteArray APTIO_UNSIGNED_CAPSULE_GUID; // 14EEBB90-890A-43DB-AED1-5D3C4588A418

#pragma pack(pop)

struct ParserContext;

// The flags of the header. Only these are known, and the signature is verified only with known ones
#define APTIO_CAPSULE_FLAG_PSS 0x00000001U // Set in capsules whose signature has PSS padding
#define APTIO_CAPSULE_FLAG_HEADER_SIGNED                                                                          \
    0x00000002U                                   // The signature covers the header up to the certificate's data
#define APTIO_CAPSULE_FLAG_KEY_SIGNED 0x00000004U // The root key signs the modulus of the signing key alone
#define APTIO_CAPSULE_FLAG_EMPTY      0x00000008U // Set in copies built without a signature
#define APTIO_CAPSULE_FLAG_UNUSED     0x00000010U // Set in some capsules, with no effect on the signature
#define APTIO_CAPSULE_FLAG_HMFT       0x00000020U // The header holds a hashed ROM layout instead of the map
#define APTIO_CAPSULE_FLAG_ALWAYS     0x00010000U // Set in every capsule
#define APTIO_CAPSULE_KNOWN_FLAGS     0x0001003FU
// The names of the flags of UEFI capsules and of those above whose meaning is known
std::vector<ItemInfo::BitName> aptioCapsuleFlagNames();

// Bytes a signature covers, in the header or in the image the capsule holds
struct AptioSignedRange {
    bool inHeader;
    UINT32 offset;
    UINT32 size;
    bool operator==(const AptioSignedRange & other) const
    {
        return inHeader == other.inHeader && offset == other.offset && size == other.size;
    }
};

// What verifying the signatures of the header found. The signing key signs the image, and the root key the
// firmware trusts signs the signing key, unless the certificate holds no root key
struct AptioSignature {
    AptioSignature() : result(0), rootResult(0), reason(NULL), isTooMuch(false) { }
    UINT8 result;       // One of IntegrityResults for the signature of the image, 0 when it isn't set
    UINT8 rootResult;   // The same for the root key's signature, 0 when there is no root key or it isn't set
    const char* reason; // Why the signature of the image isn't verified, NULL when it is
    bool isTooMuch;     // It isn't verified because there is too much to hash
    ItemInfo info;      // A line for each signature
    std::vector<AptioSignedRange> ranges;     // What the signature of the image covers
    std::vector<AptioSignedRange> rootRanges; // What the root key's signature covers
};

// Verifies the signatures of the header, from its start, for the image it signs. An image picked out of more
// data isn't certain, and a signature that fails over it is then not verified
AptioSignature verifyAptioSignature(ParserContext & context, const UByteArray & header, const UByteArray & image,
                                    const bool imageIsCertain);

// The names of the leaked keys among the signing key and the root key of an RSA2048/SHA256 certificate behind an
// Aptio capsule header, and empty names for keys that aren't leaked or aren't there
void findLeakedAptioKeys(const ByteReader & header, UString & signingKey, UString & rootKey);

// Records what the signatures cover, with the header and the image at these offsets of the opened image, and
// lists it with the results in the Security tab. A source in decompressed data has no bytes in the image, so it
// gets no records and only its results are listed
void addAptioSignatureFacts(ParserContext & context, const AptioSignature & signature, const UModelIndex & source,
                            const UINT32 headerOffset, const UINT32 imageOffset);

// The subtype of the section with the copy, in the file 414D94AD-998D-47D2-BFCD-4E882241DE32. A firmware image
// without a capsule around it keeps its certificate and the map of the areas it signs there
extern const UByteArray AMI_CAPSULE_HEADER_SECTION_GUID; // 5A88641B-BBB9-4AA6-80F7-498AE407C31F
// The one of the copy with a hashed ROM layout, in the file 68D1FED0-143E-479C-BF39-456E98B4FAC5
extern const UByteArray AMI_HASHED_HEADER_SECTION_GUID; // 72A45C4B-F348-408F-B913-F7839F247CE2

// The bytes of the image that the copy in an item belongs to, and the item they are from, the nearest around it
// of the image's size. A file of the whole image with more data behind it, as some update files are, holds the
// image at its start
UByteArray aptioHeaderImage(const TreeModel* model, const UModelIndex & index, const APTIO_CAPSULE_HEADER & header,
                            UModelIndex & image);

// Parses the body of the section. Adds nothing to the tree and fails if it doesn't start with the header of a
// signed Aptio capsule whose map of areas, if it has one, lies in the body
USTATUS parseAmiCapsuleHeader(ParserContext & context, const UModelIndex & index);

#endif // AMI_CAPSULE_HEADER_H
