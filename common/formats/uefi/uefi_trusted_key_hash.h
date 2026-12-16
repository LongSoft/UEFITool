/* uefi_trusted_key_hash.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The hashes of the RSA keys a module accepts for RSA2048/SHA256 signatures.
 */

#ifndef UEFI_TRUSTED_KEY_HASH_H
#define UEFI_TRUSTED_KEY_HASH_H

#include "../../parsercontext.h"
#include "../../ubytearray.h"

// EDK2 links the check of RSA2048/SHA256 signed sections and capsules into the modules that extract them. Such a
// module holds the GUID of that certificate type, and the SHA-256 of each key it accepts
// (PcdRsa2048Sha256PublicKeyBuffer). Warns on the image's section when one of the keys is leaked
void checkTrustedKeyHashes(ParserContext & context, const UModelIndex & index, const UByteArray & image);

#endif // UEFI_TRUSTED_KEY_HASH_H
