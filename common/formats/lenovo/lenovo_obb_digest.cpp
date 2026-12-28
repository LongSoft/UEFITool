/* lenovo_obb_digest.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of the files with the digest of the main volume, called for their raw sections.
 */

#include "lenovo_obb_digest.h"

#include <map>
#include <string>
#include <vector>

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../records.h"
#include "../../types.h"
#include "../../utility.h"
#include "../intel/intel_boot_guard.h"

extern const UByteArray LENOVO_OBB_DIGEST_FILE_GUID // F57757FC-2603-404F-AAE2-34C6232388E8
    ("\xFC\x57\x77\xF5\x03\x26\x4F\x40\xAA\xE2\x34\xC6\x23\x23\x88\xE8", 16);
extern const UByteArray LENOVO_OBB_DIGEST_RANGE_FILE_GUID // 9073C955-F663-4CFE-9C04-136E0CAF2836
    ("\x55\xC9\x73\x90\x63\xF6\xFE\x4C\x9C\x04\x13\x6E\x0C\xAF\x28\x36", 16);

bool isLenovoObbDigestFile(const UByteArray & fileGuid)
{
    return fileGuid == LENOVO_OBB_DIGEST_FILE_GUID || fileGuid == LENOVO_OBB_DIGEST_RANGE_FILE_GUID;
}

USTATUS parseLenovoObbDigest(ParserContext & context, const UModelIndex & section)
{
    TreeModel* model = context.model;
    const UByteArray data = model->body(section);
    const bool hasRange = data.size() == sizeof(LENOVO_OBB_DIGEST_RANGE);
    if (!hasRange && data.size() != sizeof(LENOVO_OBB_DIGEST))
        return U_INVALID_PARAMETER;
    if (isUniformByte(data, ERASED_BYTE)) {
        model->addInfoLine(section, UString("Volume hash: not set"));
        return U_SUCCESS;
    }
    ItemInfo info;
    info.text("SHA-256 hash", hexBytes(byteString(data.left(SHA256_HASH_SIZE))));
    LENOVO_OBB_DIGEST_RANGE range;
    if (hasRange && ByteReader(data).read(0, range)) {
        info.hex("Volume address", range.Address, 8);
        info.size("Volume size", range.Size);
    }
    model->addInfoLine(section, info.toString());
    context.verifyLater(ItemLists::LenovoObbDigests, section);
    return U_SUCCESS;
}

// The volumes of the image that lie in no other one, by the SHA-256 of all their bytes. Those in decompressed data
// have no place in the image that a digest could cover
struct HashedVolumes {
    std::map<std::string, std::vector<UModelIndex>> byHash;
    bool isComplete;
};

static void hashVolumes(ParserContext & context, const UModelIndex & index, HashedVolumes & volumes)
{
    const TreeModel* model = context.model;
    if (model->compressed(index))
        return;
    if (model->type(index) == Types::Volume) {
        if (!context.takeHashingBudget(model->fullSize(index)))
            volumes.isComplete = false;
        else
            volumes.byHash[byteString(hashOf(TCG_HASH_ALGORITHM_ID_SHA256, model->full(index)))].push_back(index);
        return;
    }
    for (int i = 0; i < model->rowCount(index); i++)
        hashVolumes(context, model->index(i, 0, index), volumes);
}

void verifyLenovoObbDigests(ParserContext & context)
{
    const std::vector<UModelIndex> & sections = context.itemsToVerify[ItemLists::LenovoObbDigests];
    if (sections.empty())
        return;
    TreeModel* model = context.model;
    HashedVolumes volumes;
    volumes.isComplete = true;
    hashVolumes(context, model->index(0, 0), volumes);
    for (size_t i = 0; i < sections.size() && i < MAX_VERIFIED_ITEMS; i++) {
        const UByteArray digest = model->body(sections[i]).left(SHA256_HASH_SIZE);
        const std::map<std::string, std::vector<UModelIndex>>::const_iterator found =
            volumes.byHash.find(byteString(digest));
        ItemInfo info;
        if (found == volumes.byHash.end()) {
            const char* reason = "no volume of the image has it";
            if (!volumes.isComplete)
                reason = "there is too much to hash";
            info.notVerified("Volume hash", reason);
            context.addUnplacedHash(sections[i], IntegrityMechanisms::LenovoObbDigest,
                                    TCG_HASH_ALGORITHM_ID_SHA256, IntegrityResults::NotVerified);
            model->addInfoLine(sections[i], info.toString());
            continue;
        }
        info.result("Volume hash", true);
        // An image with a backup of the BIOS has the volume twice
        for (size_t v = 0; v < found->second.size(); v++) {
            const UModelIndex & volume = found->second[v];
            info.hex("Base of the volume", model->base(volume));
            context.integrityGroups++;
            context.addIntegrity(sections[i], IntegrityMechanisms::LenovoObbDigest, TCG_HASH_ALGORITHM_ID_SHA256,
                                 IntegrityResults::Valid, context.integrityGroups, model->base(volume),
                                 model->fullSize(volume));
            context.addStoredHash(sections[i], context.integrityGroups, TCG_HASH_ALGORITHM_ID_SHA256,
                                  model->headerSize(sections[i]));
        }
        model->addInfoLine(sections[i], info.toString());
    }
    context.leaveUnverified(sections, MAX_VERIFIED_ITEMS, "Volume hash", "Lenovo volume hashes",
                            IntegrityMechanisms::LenovoObbDigest, TCG_HASH_ALGORITHM_ID_SHA256);
}
