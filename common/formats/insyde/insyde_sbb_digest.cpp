/* insyde_sbb_digest.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of the file with Insyde's digest, called for its raw section, and the check of what it covers.
 */

#include "insyde_sbb_digest.h"

#include <algorithm>
#include <cstring>
#include <iterator>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../protectedranges.h"
#include "../../records.h"
#include "../../utility.h"
#include "../intel/intel_boot_guard.h"
#include "insyde_flash_device_map.h"

extern const UByteArray INSYDE_SBB_DIGEST_FILE_GUID // B2DA2CA8-7259-4F79-64A4-F712625ED2C9
    ("\xA8\x2C\xDA\xB2\x59\x72\x79\x4F\x64\xA4\xF7\x12\x62\x5E\xD2\xC9", 16);

// The areas that change on a machine, or that its vendor fills in later. The digest takes them as FFh
static const char* const BLANK_AREAS[] = {
    // 773C5374-81D1-4D43-B293-F3D74F181D6B, variables
    "\x74\x53\x3C\x77\xD1\x81\x43\x4D\xB2\x93\xF3\xD7\x4F\x18\x1D\x6B",
    // C8416E04-9934-4079-BE9A-39F8D6028498, state of the fault tolerant write
    "\x04\x6E\x41\xC8\x34\x99\x79\x40\xBE\x9A\x39\xF8\xD6\x02\x84\x98",
    // B78E15D3-F0A5-4248-8E2F-D3157AEF8836, backup of the fault tolerant write
    "\xD3\x15\x8E\xB7\xA5\xF0\x48\x42\x8E\x2F\xD3\x15\x7A\xEF\x88\x36",
    // F392B582-1F08-4E95-B51D-598B19F6993F, Lenovo's supervisor password
    "\x82\xB5\x92\xF3\x08\x1F\x95\x4E\xB5\x1D\x59\x8B\x19\xF6\x99\x3F",
    // B344EB1A-F97E-4F14-A1E1-7E63BC40C8CE, MSDM table
    "\x1A\xEB\x44\xB3\x7E\xF9\x14\x4F\xA1\xE1\x7E\x63\xBC\x40\xC8\xCE",
    // 62FAC638-C6B6-42B7-90C3-887555E98C8B
    "\x38\xC6\xFA\x62\xB6\xC6\xB7\x42\x90\xC3\x88\x75\x55\xE9\x8C\x8B",
    // D6718CCC-8D3A-4C8F-8B8B-B42D555DDEFA
    "\xCC\x8C\x71\xD6\x3A\x8D\x8F\x4C\x8B\x8B\xB4\x2D\x55\x5D\xDE\xFA",
    // A97144DF-D4A3-45CB-82EB-B61BC4A12907
    "\xDF\x44\x71\xA9\xA3\xD4\xCB\x45\x82\xEB\xB6\x1B\xC4\xA1\x29\x07",
    // B97144DF-D4A3-45CB-82EB-B61BC4A12908
    "\xDF\x44\x71\xB9\xA3\xD4\xCB\x45\x82\xEB\xB6\x1B\xC4\xA1\x29\x08",
};

// D9DDACA2-0816-48F3-ADED-6B71656B248A, variable defaults. Only the copy that the factory makes is blank
static const char* const DEFAULTS_AREA = "\xA2\xAC\xDD\xD9\x16\x08\xF3\x48\xAD\xED\x6B\x71\x65\x6B\x24\x8A";
static const char* const FACTORY_COPY_ID = "\x00\xC0\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00";
// A73EF3BF-33CC-43A9-B39C-A912C7489A57, firmware of the embedded controller
static const char* const CONTROLLER_AREA = "\xBF\xF3\x3E\xA7\xCC\x33\xA9\x43\xB3\x9C\xA9\x12\xC7\x48\x9A\x57";
// 8964FEDC-6FE7-4E1E-A55E-FF821D71FFCF, changes to the SMBIOS tables
static const char* const SMBIOS_AREA = "\xDC\xFE\x64\x89\xE7\x6F\x1E\x4E\xA5\x5E\xFF\x82\x1D\x71\xFF\xCF";
// 201D65E5-BE23-4875-80F8-B1D4795E7E08, areas without a name, of which only small ones can be blank
static const char* const UNNAMED_AREA = "\xE5\x65\x1D\x20\x23\xBE\x75\x48\x80\xF8\xB1\xD4\x79\x5E\x7E\x08";
static const UINT32 SMALL_AREA_SIZE = 0x1000;

// Every vendor decides about two kinds of areas. These are the choices known, the usual one first
struct BlankChoice {
    bool controller;
    bool smallAreas;
};
static const BlankChoice BLANK_CHOICES[] = { { false, true }, { true, true }, { false, false } };

static const UINT64 FLASH_END = 0x100000000ULL; // As an address

// The firmware from the first area of the map up to the backup of the boot block
struct DigestRegion {
    UINT64 end; // As an address
    HASHED_REGION_RECORD place;
    COPIED_RANGES_RECORD copies; // The backup and the boot block, with a size of 0 if they aren't known
    UINT64 addressDiff;          // Between the addresses and the offsets in the image
    std::vector<InsydeFlashArea> areas;
};

USTATUS parseInsydeSbbDigest(ParserContext & context, const UModelIndex & section)
{
    const UByteArray digest = context.model->body(section);
    if (digest.size() != sizeof(INSYDE_SBB_DIGEST))
        return U_INVALID_PARAMETER;
    ItemInfo info;
    if (isUniformByte(digest, ERASED_BYTE)) {
        info.text("SHA-256 hash", UString("not set"));
    }
    else {
        info.text("SHA-256 hash", hexBytes(byteString(digest)));
        // One in packed data isn't at a place that tells where the boot block and its backup are
        if (context.model->inImage(section))
            context.verifyLater(ItemLists::InsydeSbbDigests, section);
    }
    context.model->addInfoLine(section, info.lines());
    return U_SUCCESS;
}

static bool isOfType(const InsydeFlashArea & area, const char* const guid)
{
    return std::memcmp(&area.type, guid, sizeof(area.type)) == 0;
}

static bool isBlank(const InsydeFlashArea & area, const BlankChoice & choice)
{
    for (const char* const guid : BLANK_AREAS) {
        if (isOfType(area, guid))
            return true;
    }
    if (isOfType(area, DEFAULTS_AREA))
        return area.id == UByteArray(FACTORY_COPY_ID, sizeof(EFI_GUID));
    if (isOfType(area, CONTROLLER_AREA))
        return choice.controller;
    if (isOfType(area, UNNAMED_AREA))
        return choice.smallAreas && area.end - area.start == SMALL_AREA_SIZE;
    return choice.smallAreas && isOfType(area, SMBIOS_AREA);
}

// Finds the region by the two places of the digest, which are as far apart as the boot block at the end of the
// flash is from its backup in front of it. Returns what is missing, or NULL
static const char* findRegion(ParserContext & context, const std::vector<UModelIndex> & sections,
                              DigestRegion & region)
{
    std::set<UINT64> places;
    region.addressDiff = 0;
    for (size_t i = 0; i < sections.size() && i < MAX_VERIFIED_ITEMS; i++) {
        const UINT64 address = context.itemAddress(sections[i]);
        if (address >= FLASH_END)
            continue;
        places.insert(address);
        region.addressDiff = address - context.model->base(sections[i]);
    }
    if (places.size() < 2)
        return "the boot block has no backup";
    const UINT64 last = *places.rbegin();
    const UINT64 distance = last - *std::next(places.rbegin());
    if (last < FLASH_END - distance)
        return "the boot block has no backup";
    region.end = FLASH_END - 2 * distance;
    if (region.end < region.addressDiff)
        return "the boot block has no backup";
    region.copies.first = (UINT32)(region.end - region.addressDiff);
    region.copies.second = region.copies.first + (UINT32)distance;
    region.copies.size = (UINT32)distance;
    UINT64 start = region.end;
    const std::vector<InsydeFlashArea> areas = insydeFlashAreas(context);
    if (areas.empty())
        return "there is no flash device map";
    for (size_t i = 0; i < areas.size(); i++) {
        if (areas[i].start >= areas[i].end || areas[i].end > region.end || areas[i].start < region.addressDiff)
            continue;
        region.areas.push_back(areas[i]);
        start = std::min(start, areas[i].start);
    }
    if (region.areas.empty())
        return "no area lies in front of the backup";
    region.place.offset = (UINT32)(start - region.addressDiff);
    region.place.size = (UINT32)(region.end - start);
    return NULL;
}

// The offsets in the image of all that isn't taken as FFh
static ByteRanges hashedRanges(const DigestRegion & region, const BlankChoice & choice)
{
    ByteRanges blank;
    for (size_t i = 0; i < region.areas.size(); i++) {
        if (isBlank(region.areas[i], choice))
            blank.push_back(std::make_pair(region.areas[i].start - region.addressDiff,
                                           region.areas[i].end - region.addressDiff));
    }
    blank = joined(blank);
    const UINT64 end = (UINT64)region.place.offset + region.place.size;
    blank.push_back(std::make_pair(end, end));
    ByteRanges hashed;
    UINT64 start = region.place.offset;
    for (size_t i = 0; i < blank.size(); i++) {
        if (start < blank[i].first)
            hashed.push_back(std::make_pair(start, blank[i].first));
        start = blank[i].second;
    }
    return hashed;
}

static void addValidDigest(ParserContext & context, const UModelIndex & section, const DigestRegion & region,
                           const ByteRanges & hashed)
{
    context.integrityGroups++;
    for (size_t i = 0; i < hashed.size(); i++)
        context.addIntegrity(section, IntegrityMechanisms::InsydeSbbDigest, TCG_HASH_ALGORITHM_ID_SHA256,
                             IntegrityResults::Valid, context.integrityGroups, (UINT32)hashed[i].first,
                             (UINT32)(hashed[i].second - hashed[i].first));
    context.addStoredHash(section, context.integrityGroups, TCG_HASH_ALGORITHM_ID_SHA256,
                          context.model->headerSize(section), StoredHashForms::ErasedGaps);
    (void)context.addRecord(section, region.place);
}

void verifyInsydeSbbDigests(ParserContext & context)
{
    const std::vector<UModelIndex> sections = context.itemsToVerify[ItemLists::InsydeSbbDigests];
    if (sections.empty())
        return;
    TreeModel* model = context.model;
    DigestRegion region = { };
    const char* problem = findRegion(context, sections, region);
    std::vector<std::pair<UByteArray, ByteRanges>> known; // The hash for each choice
    if (problem == NULL) {
        problem = "no known choice of areas has it";
        for (const BlankChoice & choice : BLANK_CHOICES) {
            if (!context.takeHashingBudget(region.place.size)) {
                problem = "there is too much to hash";
                break;
            }
            const ByteRanges hashed = hashedRanges(region, choice);
            const UByteArray bytes = withErasedGaps(context.openedImage, region.place, hashed);
            known.push_back(std::make_pair(hashOf(TCG_HASH_ALGORITHM_ID_SHA256, bytes), hashed));
        }
    }
    for (size_t i = 0; i < sections.size() && i < MAX_VERIFIED_ITEMS; i++) {
        const UByteArray digest = model->body(sections[i]);
        if (region.copies.size != 0)
            (void)context.addRecord(sections[i], region.copies);
        ItemInfo info;
        size_t choice = 0;
        while (choice < known.size() && known[choice].first != digest)
            choice++;
        if (choice == known.size()) {
            info.notVerified("Hash", problem);
            context.addUnplacedHash(sections[i], IntegrityMechanisms::InsydeSbbDigest,
                                    TCG_HASH_ALGORITHM_ID_SHA256, IntegrityResults::NotVerified);
        }
        else {
            info.result("Hash", true);
            const UINT32 lastAddress = (UINT32)(region.end - 1);
            info.range("Hashed addresses", lastAddress - region.place.size + 1, lastAddress);
            addValidDigest(context, sections[i], region, known[choice].second);
        }
        model->addInfoLine(sections[i], info.lines());
    }
    context.leaveUnverified(sections, MAX_VERIFIED_ITEMS, "Hash", "digests of the boot block",
                            IntegrityMechanisms::InsydeSbbDigest, TCG_HASH_ALGORITHM_ID_SHA256);
}
