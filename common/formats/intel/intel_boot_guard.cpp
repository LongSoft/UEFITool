/* intel_boot_guard.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 What the parts of Intel's Boot Guard have in common, called by the parsers of each of them.
 */

#include "intel_boot_guard.h"

#include "../../iteminfo.h"
#include "../../keydatabase.h"
#include "../../parsercontext.h"
#include "../../types.h"

const BootGuardPart bootGuardModule = { "ACM", "ACM" };
const BootGuardPart bootGuardKeyManifest = { "Key Manifest", "Key manifest" };
const BootGuardPart bootGuardBootPolicy = { "Boot Policy", "Boot policy" };

void addBootGuardInfo(ParserContext & context, const UModelIndex & index, const UString & line)
{
    const UINT8 type = context.model->type(index);
    if (type == Types::IntelAcm || type == Types::BootGuardManifest)
        context.model->addInfoLine(index, line);
}

// Only the first key of each part is kept: images have one ACM and one manifest of each kind, while a crafted FIT
// can point thousands of entries at them. Anyone can sign manifests with a leaked key, and Boot Guard then lets
// any firmware boot
UString addBootGuardPublicKey(ParserContext & context, const BootGuardPart & part, const UByteArray & pem,
                              const UModelIndex & index)
{
    if (pem.isEmpty())
        return UString();
    const UString name(part.name);
    for (size_t i = 0; i < context.bootGuardKeys.size(); i++) {
        if (context.bootGuardKeys[i].first == name)
            return UString();
    }
    context.bootGuardKeys.push_back(std::pair<UString, UByteArray>(name, pem));

    const UString leakedKey = leakedKeyLookup(pem);
    if (leakedKey.isEmpty())
        return UString();
    const UString label = UString(part.label) + UString(" public key is leaked");
    ItemInfo line;
    line.phrases(label.toLocal8Bit(), leakedKey);
    addBootGuardInfo(context, index, line.lines());
    context.msgWarning(BootGuardMessages::KeyLeaked,
                       UString("Opened image uses a leaked Boot Guard ")
                           + name
                           + UString(" key (")
                           + leakedKey
                           + UString("), rendering its Boot Guard useless"),
                       index);
    return line.toString();
}
