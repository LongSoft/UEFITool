/* intel_me_manifest.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The manifests of Intel's ME, TXE and CSE firmware, whose items the formats that hold them add.
 */

#include "intel_me_manifest.h"

#include <string>

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../keydatabase.h"
#include "../../me.h"
#include "../../messagenumbers.h"
#include "../../parsercontext.h"
#include "../../utility.h"

UByteArray cpdManifestPublicKeyPem(const UByteArray & manifest)
{
    const ByteReader reader(manifest);
    CPD_MANIFEST_HEADER header;
    if (!reader.read(0, header) || header.HeaderId != ME_MANIFEST_HEADER_ID || header.ExponentSize != 1)
        return UByteArray();
    const UINT64 modulusSize = (UINT64)header.ModulusSize * sizeof(UINT32);
    const UINT64 keyEnd = sizeof(CPD_MANIFEST_HEADER) + 2 * modulusSize + sizeof(UINT32);
    UINT32 exponent = 0;
    if (modulusSize == 0
        || modulusSize > 512
        || keyEnd > (UINT64)header.HeaderLength * sizeof(UINT32)
        || !reader.read(sizeof(CPD_MANIFEST_HEADER) + modulusSize, exponent))
        return UByteArray();
    return rsaPublicKeyPem(std::string(manifest.constData() + sizeof(CPD_MANIFEST_HEADER), (size_t)modulusSize),
                           exponent);
}

UModelIndex addMeManifest(ParserContext & context, const UINT32 offset, const UINT8 type, const UINT8 subtype,
                          const UString & name, const UByteArray & header, const UByteArray & body,
                          const UModelIndex & parent)
{
    TreeModel* model = context.model;
    CPD_MANIFEST_HEADER manifestHeader = { };
    (void)ByteReader(header).read(0, manifestHeader);
    const UINT32 headerLength = manifestHeader.HeaderLength * (UINT32)sizeof(UINT32);
    const UINT32 manifestSize = manifestHeader.Size * (UINT32)sizeof(UINT32);
    const UINT32 modulusSize = manifestHeader.ModulusSize * (UINT32)sizeof(UINT32);
    const UINT32 exponentSize = manifestHeader.ExponentSize * (UINT32)sizeof(UINT32);
    ItemInfo info;
    info.number("Header type", manifestHeader.HeaderType);
    info.size("Header length", headerLength);
    info.hex("Header version", manifestHeader.HeaderVersion);
    info.hex("Flags", manifestHeader.Flags, 8);
    info.hex("Vendor", manifestHeader.Vendor);
    info.hex("Date", manifestHeader.Date);
    info.size("Size", manifestSize);
    info.text("Version",
              usprintf("%u.%u.%u.%u", manifestHeader.VersionMajor, manifestHeader.VersionMinor,
                       manifestHeader.VersionBugfix, manifestHeader.VersionBuild));
    info.number("Security version number", manifestHeader.SecurityVersion);
    info.size("Modulus size", modulusSize);
    info.size("Exponent size", exponentSize);
    const UString leakedKey = leakedKeyLookup(cpdManifestPublicKeyPem(header));
    if (!leakedKey.isEmpty())
        info.phrases("Signing key is leaked", leakedKey);

    const UModelIndex index = model->addItem(offset, type, subtype, name, UString(), info.lines(), header, body,
                                             UByteArray(), Fixed, parent);
    if (!leakedKey.isEmpty()) {
        context.msgWarning(MeMessages::ManifestKeyLeaked,
                           UString("Manifest is signed with a leaked key (")
                               + leakedKey
                               + UString("), anyone can sign a modified one"),
                           index);
    }
    return index;
}

UString getMeVersionFromPartition(const UByteArray & partition)
{
    // Search for new signature
    UINT32 mn2Sig = ME_VERSION_SIGNATURE2; // $MN2
    UByteArray sig2(reinterpret_cast<const char*>(&mn2Sig), sizeof(mn2Sig));
    INT32 vOff = (INT32)partition.indexOf(sig2);
    if (vOff < 0) { // No $MN2 in this partition
        // Search for old signature
        UINT32 manSig = ME_VERSION_SIGNATURE; // $MAN
        UByteArray sig(reinterpret_cast<const char*>(&manSig), sizeof(manSig));
        vOff = (INT32)partition.indexOf(sig);
        if (vOff < 0) { // No $MAN in this partition
            return UString("");
        }
    }

    ME_VERSION ver;
    if (!ByteReader(partition).read((UINT32)vOff, ver))
        return UString(""); // Not enough data
    return usprintf("%u.%u.%u.%u", ver.Major, ver.Minor, ver.Bugfix, ver.Build);
}
