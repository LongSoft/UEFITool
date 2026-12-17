/* uefi_trusted_key_hash.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The check of the key hashes a module accepts against the leaked keys.
 */

#include "uefi_trusted_key_hash.h"

#include <vector>

#include "../../keydatabase.h"
#include "../../messagenumbers.h"
#include "../../treemodel.h"
#include "uefi_pe.h"
#include "uefi_section.h"

void checkTrustedKeyHashes(ParserContext & context, const UModelIndex & index, const UByteArray & image)
{
    if (image.indexOf(EFI_CERT_TYPE_RSA2048_SHA256_GUID) < 0)
        return;
    const std::vector<UString> leaked = leakedKeyHashesIn(image);
    for (size_t i = 0; i < leaked.size(); i++) {
        context.model->addInfo(index, leakedKeyInfo("Trusted key is leaked", leaked[i]));
        context.msgWarning(PeMessages::TrustedKeyLeaked,
                           UString("Image trusts a leaked key for RSA2048/SHA256 signatures (")
                               + leaked[i]
                               + UString("), anyone can sign sections and capsules it accepts"),
                           index);
    }
}
