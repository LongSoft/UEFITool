/* intel_boot_guard.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 What the parts of Intel's Boot Guard have in common: its modules, key manifests and boot policies.
 */

#ifndef INTEL_BOOT_GUARD_H
#define INTEL_BOOT_GUARD_H

#include "../../basetypes.h"
#include "../../messages.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"
#include "../../ustring.h"

struct ParserContext;

namespace BootGuardMessages {
enum BootGuardMessage {
    AcmWithoutKeyManifest = MessageFormats::BootGuard + 1,
    KeyManifestWithoutBootPolicy = MessageFormats::BootGuard + 2,
    ManifestSignatureInvalid = MessageFormats::BootGuard + 3,
    BootPolicyKeyHashDiffers = MessageFormats::BootGuard + 4,
    KeyLeaked = MessageFormats::BootGuard + 5,
};
}

// A part of Boot Guard that is signed: its name in messages and in the list of keys, and the one a line starts
// with
struct BootGuardPart {
    const char* name;
    const char* label;
};
extern const BootGuardPart bootGuardModule;
extern const BootGuardPart bootGuardKeyManifest;
extern const BootGuardPart bootGuardBootPolicy;

// Adds a line to the info of the item, if the part has one of its own
void addBootGuardInfo(ParserContext & context, const UModelIndex & index, const UString & line);

// Keeps the public key of a part, as a PEM text, for the export of keys. Returns the lines for the Security tab,
// which are empty unless the key is a leaked one
UString addBootGuardPublicKey(ParserContext & context, const BootGuardPart & part, const UByteArray & pem,
                              const UModelIndex & index);

#endif // INTEL_BOOT_GUARD_H
