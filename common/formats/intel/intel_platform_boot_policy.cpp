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
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"
#include "../uefi/uefi_file.h"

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
    INTEL_PLATFORM_BOOT_POLICY_ELEMENT element = { };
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
    const LE_UINT32 letterBytes = signature;
    const UString letters = fieldText(reinterpret_cast<const char*>(&letterBytes), sizeof(letterBytes));
    if (letters.size() == (int)sizeof(signature))
        return letters;
    return usprintf("%08Xh", signature);
}

static UString elementText(const IntelPlatformBootPolicyElement & element)
{
    return elementName(element.signature) + usprintf(", data size %Xh", (UINT32)element.data.size());
}

static void addElement(const IntelPlatformBootPolicyElement & element, ItemInfo & text, UByteArray & keyHash)
{
    text.text("Element", elementText(element));
    INTEL_PLATFORM_BOOT_POLICY_BTGC btgc;
    if (!readBtgc(element, btgc))
        return;
    const std::string unknown(reinterpret_cast<const char*>(btgc.Unknown), sizeof(btgc.Unknown));
    keyHash = UByteArray(reinterpret_cast<const char*>(btgc.KeyHash), sizeof(btgc.KeyHash));
    text.text("Unknown", hexBytes(unknown));
    text.text("Key hash (SHA384)", hexBytes(byteString(keyHash)));
}

// The signature of an element alone proves little. But the header has only zeros behind the size, the first
// element has the key hash, and the elements fill the policy to its last byte
UINT32 intelPlatformBootPolicySize(RawAreaSearch & search, const UINT32 offset)
{
    const UINT32 reservedOffset = offset + offsetof(INTEL_PLATFORM_BOOT_POLICY_HEADER, Reserved);
    INTEL_PLATFORM_BOOT_POLICY_HEADER header;
    if (!search.reader.read(offset, header)
        || header.TotalSize > INTEL_PLATFORM_BOOT_POLICY_MAX_SIZE
        || !isFilledWith(search.reader, reservedOffset, sizeof(header.Reserved), 0))
        return 0;

    IntelPlatformBootPolicy policy;
    INTEL_PLATFORM_BOOT_POLICY_BTGC btgc;
    if (!readIntelPlatformBootPolicy(search.reader, offset, policy)
        || policy.elements.empty()
        || !readBtgc(policy.elements[0], btgc))
        return 0;
    size_t size = sizeof(header);
    for (size_t i = 0; i < policy.elements.size(); i++)
        size += sizeof(INTEL_PLATFORM_BOOT_POLICY_ELEMENT) + policy.elements[i].data.size();
    if (size != policy.size || isBodyOfRawFile(search.reader, offset, policy.size))
        return 0;
    return policy.size;
}

USTATUS parseIntelPlatformBootPolicy(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                                     const UModelIndex & parent)
{
    IntelPlatformBootPolicy policy;
    if (!readIntelPlatformBootPolicy(ByteReader(data), 0, policy))
        return U_INVALID_PARAMETER;
    ItemInfo info;
    info.size("Total size", policy.size);
    for (size_t i = 0; i < policy.elements.size(); i++)
        info.text("Element", elementText(policy.elements[i]));
    const int headerSize = (int)sizeof(INTEL_PLATFORM_BOOT_POLICY_HEADER);
    context.model->addItem(localOffset, Types::PlatformBootPolicy, 0, UString("Platform boot policy"), UString(),
                           info.lines(), data.left(headerSize), data.mid(headerSize), UByteArray(),
                           fixedStateInRawArea(context.model, parent), parent);
    return U_SUCCESS;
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
    ItemInfo line;
    line.result("Key hash", valid);
    info.add(line);
    addBootGuardInfo(context, item, line.lines());
    if (!valid) {
        context.msgError(PlatformBootPolicyMessages::KeyHashDiffers,
                         UString("Platform Boot Policy key hash differs from the Key Manifest's public key hash"),
                         item);
    }
}
