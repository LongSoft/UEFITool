/* intel_platform_boot_policy.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.
 */

#include "intel_platform_boot_policy.h"

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../utility.h"

bool readIntelPlatformBootPolicy(const ByteReader & reader, const UINT64 offset, IntelPlatformBootPolicy & policy)
{
    INTEL_PLATFORM_BOOT_POLICY_HEADER header;
    if (!reader.read(offset, header)
        || header.TotalSize < sizeof(header)
        || !reader.fits(offset, header.TotalSize))
        return false;
    policy.size = header.TotalSize;
    policy.elements.clear();
    policy.damagedElement = 0;

    UINT32 position = sizeof(header);
    INTEL_PLATFORM_BOOT_POLICY_ELEMENT element;
    while (policy.size - position >= sizeof(element)) {
        if (policy.elements.size() == INTEL_PLATFORM_BOOT_POLICY_MAX_ELEMENTS)
            return false;
        (void)reader.read(offset + position, element);
        if (element.Size > policy.size - position - sizeof(element)) {
            policy.damagedElement = position;
            break;
        }
        IntelPlatformBootPolicyElement found;
        found.signature = element.Signature;
        (void)reader.readArray(offset + position + sizeof(element), element.Size, found.data);
        policy.elements.push_back(found);
        position += sizeof(element) + element.Size;
    }
    return true;
}

// The data of a BTGC element, if this is one
static bool readBtgc(const IntelPlatformBootPolicyElement & element, INTEL_PLATFORM_BOOT_POLICY_BTGC & btgc)
{
    if (element.signature != INTEL_PLATFORM_BOOT_POLICY_BTGC_SIGNATURE || element.data.size() < sizeof(btgc))
        return false;
    memcpy(&btgc, element.data.data(), sizeof(btgc));
    return true;
}

// The signatures are four letters each
static UString elementName(const UINT32 signature)
{
    const UString letters = fieldText(reinterpret_cast<const char*>(&signature), sizeof(signature));
    if (letters.size() == (int)sizeof(signature))
        return letters;
    return usprintf("%08Xh", signature);
}

static void addElement(const IntelPlatformBootPolicyElement & element, ItemInfo & text, UByteArray & keyHash)
{
    const UINT32 size = (UINT32)element.data.size();
    INTEL_PLATFORM_BOOT_POLICY_BTGC btgc;
    if (!readBtgc(element, btgc)) {
        text.text("Element", elementName(element.signature) + usprintf(", data size %Xh", size));
        return;
    }
    const std::string unknown(reinterpret_cast<const char*>(btgc.Unknown), sizeof(btgc.Unknown));
    keyHash = UByteArray(reinterpret_cast<const char*>(btgc.KeyHash), sizeof(btgc.KeyHash));
    text.text("Element", usprintf("BTGC, data size %Xh", size));
    text.text("Unknown", hexBytes(unknown));
    text.text("Key hash (SHA384)", hexBytes(byteString(keyHash)));
}

USTATUS showIntelPlatformBootPolicy(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                                    const UModelIndex & item, ItemInfo & info, UByteArray & keyHash)
{
    IntelPlatformBootPolicy policy;
    if (!readIntelPlatformBootPolicy(ByteReader(data), localOffset, policy))
        return U_INVALID_PARAMETER;
    info.hex("Local offset", localOffset, 8);
    info.size("Total size", policy.size);

    ItemInfo text;
    text.hex("Total size", policy.size);
    for (size_t i = 0; i < policy.elements.size(); i++)
        addElement(policy.elements[i], text, keyHash);
    if (policy.damagedElement != 0) {
        context.msgError(
            PlatformBootPolicyMessages::ElementTooBig,
            usprintf("Platform Boot Policy element at %Xh runs past the policy", policy.damagedElement), item);
    }
    const UINT32 base = context.model->base(item) + localOffset;
    context.securityInfo += usprintf("Platform Boot Policy found at base %Xh\n", base) + text.toString() + "\n";
    return U_SUCCESS;
}

void verifyPlatformBootPolicyKeyHash(ParserContext & context, const UByteArray & keyHash,
                                     const BootGuardChain & chain, const UModelIndex & item, ItemInfo & info)
{
    if (keyHash.isEmpty() || chain.manifestKeyHash.isEmpty())
        return;
    const bool valid = keyHash == chain.manifestKeyHash;
    info.result("Key hash", valid);
    if (!valid) {
        context.msgError(PlatformBootPolicyMessages::KeyHashDiffers,
                         UString("Platform Boot Policy key hash differs from the Key Manifest's public key hash"),
                         item);
    }
}
