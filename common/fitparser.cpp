/* fitparser.cpp

 Copyright (c) 2022, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 */
#include "fitparser.h"

#include "intel_fit.h"
#include "ffs.h"
#include "iteminfo.h"
#include "messagenumbers.h"
#include "records.h"
#include "resolver.h"
#include "types.h"
#include "utility.h"
#include "crypto/sha2.h"
#include "crypto/sm3.h"
#include "crypto/rsa.h"
#include "bytereader.h"
#include "keydatabase.h"

#include "umemstream.h"
#include "kaitai/kaitaistream.h"
#include "generated/kaitai_intel_acbp_v1.h"
#include "generated/kaitai_intel_acbp_v2.h"
#include "generated/kaitai_intel_keym_v1.h"
#include "generated/kaitai_intel_keym_v2.h"
#include "generated/kaitai_intel_acm.h"

#include <algorithm>
#include <map>

// Some v2 Boot Policies store the hash of no data as their post-IBB hash, which no range of the image can
// match: they protect no post-IBB range
static bool isHashOfNoData(const UINT16 algorithm, const UByteArray & hash)
{
    const UINT8 none = 0;
    UINT8 noDataHash[SHA384_HASH_SIZE] = { };
    if (algorithm == TCG_HASH_ALGORITHM_ID_SHA256 && hash.size() == SHA256_HASH_SIZE)
        sha256(&none, 0, noDataHash);
    else if (algorithm == TCG_HASH_ALGORITHM_ID_SHA384 && hash.size() == SHA384_HASH_SIZE)
        sha384(&none, 0, noDataHash);
    else
        return false;
    return hash == UByteArray(reinterpret_cast<const char*>(noDataHash), hash.size());
}

// The name of a component as it starts a label: messages write it with two capitals, labels with one
static UString componentLabel(const UString & kind)
{
    if (kind == UString("Key Manifest"))
        return UString("Key manifest");
    if (kind == UString("Boot Policy"))
        return UString("Boot policy");
    return kind;
}

// Some v2 Boot Policies store the SM3 of four zero bytes as their SM3 IBB hash, next to hashes of other
// algorithms that match the IBB: a placeholder, which the other hashes overrule
static bool isSm3Placeholder(const UINT16 algorithm, const UByteArray & hash)
{
    if (algorithm != TCG_HASH_ALGORITHM_ID_SM3 || hash.size() != SM3_HASH_SIZE)
        return false;
    const UINT8 zeros[4] = { };
    UINT8 placeholder[SM3_HASH_SIZE] = { };
    sm3(zeros, sizeof(zeros), placeholder);
    return hash == UByteArray(reinterpret_cast<const char*>(placeholder), SM3_HASH_SIZE);
}

// The FIT entries of one manifest kind: how many there are, and the entry whose manifest the checks run on
struct FitManifests {
    UINT32 count;
    UINT32 checked;
    bool differ;
};

// A FIT lists one manifest of each kind. Which of several the ACM and CSME take is up to them, so the checks
// run on the first found in the image when all found name the same bytes, and on none when they differ
static FitManifests findManifests(const TreeModel* model, const UModelIndex & index,
                                  const std::vector<INTEL_FIT_ENTRY> & entries, const UINT8 type)
{
    FitManifests manifests = { 0, 0, false };
    ReferenceTarget first = { UModelIndex(), 0 };
    UByteArray firstBytes;
    for (UINT32 i = 1; i < (UINT32)entries.size() && entries[i].Type != INTEL_FIT_TYPE_HEADER; i++) {
        if (entries[i].Type != type)
            continue;
        manifests.count++;
        ReferenceTarget target;
        if (entries[i].Address == 0xFFFFFFFFULL
            || !resolvePhysicalAddress(model, index, entries[i].Address, target))
            continue;
        if (manifests.checked == 0) {
            manifests.checked = i;
            first = target;
            firstBytes = model->full(target.item).mid((int)target.offset, (int)entries[i].Size);
        }
        else if ((target.item != first.item
                  || target.offset != first.offset
                  || entries[i].Size != entries[manifests.checked].Size)
                 && model->full(target.item).mid((int)target.offset, (int)entries[i].Size) != firstBytes) {
            manifests.differ = true;
        }
    }
    if (manifests.differ)
        manifests.checked = 0;
    return manifests;
}

// A FIT found in a raw area is a table in the tree, with an item for each entry after the header
static bool isFitTable(const TreeModel* model, const UModelIndex & index)
{
    return model->type(index) == Types::DirectoryTable && model->subtype(index) == Subtypes::FitTable;
}

// Adds the ranges a _FBM table lists: a UINT64 count, then a UINT64 address and size for each. A count the region
// can't hold is shown, and no range is read then
static void addFbmRanges(const UByteArray & data, const UINT32 offset, const UINT32 regionSize, ItemInfo & info)
{
    const char label[] = "Ranges";
    const ByteReader reader(data);
    UINT64 count = 0;
    if (!reader.read(offset, count))
        return;
    const UINT64 pairSize = 2 * sizeof(UINT64);
    if (regionSize < sizeof(count) || count > (regionSize - sizeof(count)) / pairSize) {
        info.text(label, usprintf("%" PRIu64 ", more than the region holds", count));
        return;
    }

    info.number(label, count);
    for (UINT64 i = 0; i < count; i++) {
        const UINT64 pair = (UINT64)offset + sizeof(count) + pairSize * i;
        UINT64 address = 0;
        UINT64 size = 0;
        if (!reader.read(pair, address) || !reader.read(pair + sizeof(address), size)) {
            info.text("  Others", UString("past the end of the item"));
            return;
        }
        info.text("  Address", usprintf("%" PRIX64 "h, Size: %" PRIX64 "h", address, size));
    }
}

// A FIT entry can point at the area a manifest or an ACM would take while the image holds none there, only FFh or
// 00h, and then this says so. Other data can follow an area shorter than 1000h bytes. No more than that and no
// byte past the item's end is read, so that many entries pointing at one large area cost little
bool FitParser::isEmptyFitArea(const char* kind, const UByteArray & item, const UINT32 localOffset,
                               const UINT32 entrySize, const UModelIndex & parent, ItemInfo & info)
{
    if (localOffset >= (UINT32)item.size())
        return false;
    const UINT32 size = (entrySize > 0 && entrySize < 0x1000) ? entrySize : 0x1000;
    const UINT32 emptyByte = uniformByte(item.mid(localOffset, size));
    if (emptyByte != 0xFF && emptyByte != 0x00)
        return false;
    info = ItemInfo();
    info.hex("Local offset", localOffset, 8);
    info.text("Area", usprintf("empty (%02Xh)", emptyByte));
    ffsParser->msgWarning(
        FitMessages::AreaEmpty,
        usprintf("%s area at base %Xh is empty (%02Xh)", kind, model->base(parent) + localOffset, emptyByte),
        parent);
    return true;
}

// The bytes from an item's start to the end of the closest ancestor that holds size bytes at offset in the item.
// A module can run past the end of the item it starts in, such as an ACM past the end of its volume. The search
// stops at decompressed data, whose offsets don't count from its parent's bytes
static UByteArray bytesHolding(const TreeModel* model, const UModelIndex & item, const UINT32 offset,
                               const UINT64 size)
{
    UModelIndex holder = item;
    UINT64 start = 0;
    while (
        start + offset + size > model->fullSize(holder) && model->inImage(holder) && holder.parent().isValid()) {
        start += model->base(holder) - model->base(holder.parent());
        holder = holder.parent();
    }
    return model->full(holder).mid((UINT32)start);
}

// The item of an entry. A table that is damaged has none, and then its entries have no items either
UModelIndex FitParser::fitEntryItem(const FitTable & table, const UINT32 number) const
{
    if (!isFitTable(model, table.item))
        return UModelIndex();
    return model->index((int)number - 1, 0, table.item);
}

// Some build tools calculate the checksum before they set the ChecksumValid bit. The message says so, as such a
// table differs from a corrupted one
void FitParser::verifyFitChecksum(const FitTable & table)
{
    const INTEL_FIT_ENTRY & header = table.entries[0];
    const UINT32 size = (UINT32)(table.entries.size() * sizeof(INTEL_FIT_ENTRY));
    const UINT8* bytes = reinterpret_cast<const UINT8*>(table.entries.data());
    const UINT8 computed = (UINT8)(calculateChecksum8(bytes, size) + header.Checksum);
    if (!header.ChecksumValid || computed == header.Checksum)
        return;

    const UINT8 computedWithBitClear = (UINT8)(computed + INTEL_FIT_CHECKSUM_VALID_BIT);
    if (computedWithBitClear == header.Checksum) {
        ffsParser->msgError(
            FitMessages::ChecksumInvalidBitClear,
            usprintf("Invalid FIT table checksum %02Xh, should be %02Xh, it was calculated with the "
                     "ChecksumValid bit clear",
                     header.Checksum, computed),
            table.item);
        return;
    }
    ffsParser->msgError(FitMessages::ChecksumInvalid,
                        usprintf("Invalid FIT table checksum %02Xh, should be %02Xh", header.Checksum, computed),
                        table.item);
}

// More than one manifest of a kind is a fault of the image
void FitParser::findCheckedManifests(FitTable & table)
{
    const struct {
        UINT8 type;
        UINT32 & checked;
        UINT32 message;
        const char* name;
    } kinds[] = {
        { INTEL_FIT_TYPE_BOOT_GUARD_KEY_MANIFEST, table.checkedKeyManifest, FitMessages::SeveralKeyManifests,
          "Key Manifests" },
        { INTEL_FIT_TYPE_BOOT_GUARD_BOOT_POLICY, table.checkedBootPolicy, FitMessages::SeveralBootPolicies,
          "Boot Policies" },
    };
    for (size_t i = 0; i < sizeof(kinds) / sizeof(kinds[0]); i++) {
        const FitManifests found = findManifests(model, table.image, table.entries, kinds[i].type);
        kinds[i].checked = found.checked;
        if (found.count <= 1)
            continue;
        UString text = usprintf("The FIT lists %u %s where one is allowed", found.count, kinds[i].name);
        if (found.differ)
            text += UString(", and they differ, so none is checked");
        ffsParser->msgError(kinds[i].message, text, table.item);
    }
}

USTATUS FitParser::parseFit(const UModelIndex & index)
{
    if (!ffsParser->nvramMeFitParsing)
        return U_SUCCESS;

    // Reset parser state
    acmIndex = UModelIndex();
    kmIndex = UModelIndex();
    checkedKmIndex = UModelIndex();
    checkedBpIndex = UModelIndex();
    bgAcmFound = false;
    bgKeyManifestFound = false;
    bgBootPolicyFound = false;
    bgKmHash = UByteArray();
    bgKmHashAlgorithm = 0;
    bgBpKey = UByteArray();
    bgKmKeyHashSha384 = UByteArray();
    pmdaRegions.clear();

    // Check sanity
    if (!index.isValid()) {
        return U_INVALID_PARAMETER;
    }

    // Search for FIT
    FitTable table;
    table.image = index;
    findFitRecursive(index, table.item, table.offset);
    if (!table.item.isValid())
        return U_SUCCESS;

    // Explicitly set the item containing FIT as fixed
    model->setFixed(table.item, true);
    // The CPU reads the FIT before it runs any code, and runs the startup ACM it names before the BIOS
    ffsParser->addRecoveryPath(table.item, RecoveryPathReasons::Fit);
    // The parser followed the pointer to the FIT, which the builder updates when it moves the FIT
    if (ffsParser->imageState.fitPointerSource.isValid()) {
        (void)ffsParser->addReference(ffsParser->imageState.fitPointerSource,
                                      ffsParser->imageState.fitPointerField, 4, ffsParser->imageState.fitPointer,
                                      ReferenceEncodings::PhysicalAddress, ReferencePurposes::FitPointer);
    }

    // The FIT is an array of entries, the first of which is the header with the number of entries
    const UByteArray fitItem = model->full(table.item);
    const ByteReader reader(fitItem);
    INTEL_FIT_ENTRY header;
    if (!reader.read(table.offset, header) || !reader.readArray(table.offset, header.Size, table.entries)) {
        ffsParser->msgError(FitMessages::TableTooBig, UString("Not enough space to contain the whole FIT table"),
                            table.item);
        return U_INVALID_FIT;
    }
    if (table.entries.empty()) {
        ffsParser->msgError(FitMessages::HeaderSizeZero, UString("FIT header size is 0"));
        return U_INVALID_FIT;
    }
    verifyFitChecksum(table);
    if (header.Type != INTEL_FIT_TYPE_HEADER) {
        ffsParser->msgError(FitMessages::HeaderTypeInvalid, UString("Invalid FIT header type"), table.item);
        return U_INVALID_FIT;
    }
    findCheckedManifests(table);

    // What each entry leads to. The first one stands for the header, so that the numbers are those of the entries
    std::vector<FitComponent> components(1);
    for (UINT32 i = 1; i < (UINT32)table.entries.size(); i++) {
        if (table.entries[i].Type == INTEL_FIT_TYPE_HEADER) {
            ffsParser->msgError(FitMessages::SecondHeader,
                                UString("Second FIT header found, the table is damaged"), table.item);
            return U_INVALID_FIT;
        }
        components.push_back(findFitComponent(table, i));
    }

    // These compare an entry with others that can come after it, so they wait for all of them
    verifyPolicyKeyHashes(components);
    namePmdaRegions(table, components);
    showFitComponents(table, components);
    verifyBootGuardChain();
    return U_SUCCESS;
}

// Finds the item an entry points at, which the processor expects at that address, and parses what it is
FitParser::FitComponent FitParser::findFitComponent(const FitTable & table, const UINT32 number)
{
    const INTEL_FIT_ENTRY & entry = table.entries[number];
    FitComponent component;
    component.name = fitEntryTypeToUString(entry.Type);
    component.namedByContents = false;
    component.size = entry.Size;
    if (entry.Type == INTEL_FIT_TYPE_BIOS_STARTUP_MODULE)
        component.size *= INTEL_FIT_STARTUP_MODULE_SIZE_UNIT;

    // Version 0 of the TXT and TPM policies holds an index and the I/O ports to reach it in place of the address
    const bool isPolicy = entry.Type == INTEL_FIT_TYPE_TXT_POLICY || entry.Type == INTEL_FIT_TYPE_TPM_POLICY;
    if (isPolicy && entry.Version == INTEL_FIT_POLICY_VERSION_INDEX_IO) {
        INTEL_FIT_INDEX_IO_ADDRESS policy;
        memcpy(&policy, reinterpret_cast<const UINT8*>(&entry), sizeof(policy));
        component.info.hex("Index", policy.Index, 4);
        component.info.hex("Bit position", policy.BitPosition, 2);
        component.info.hex("Access width", policy.AccessWidthInBytes, 2);
        component.info.hex("Data register address", policy.DataRegisterAddress, 4);
        component.info.hex("Index register address", policy.IndexRegisterAddress, 4);
        return component;
    }
    if (entry.Address == INTEL_FIT_ADDRESS_PLACEHOLDER)
        return component;

    // Every address an entry holds is a reference the builder keeps right, wherever it points; an unused entry
    // holds none
    const bool inImage = entry.Address >= ffsParser->imageState.addressDiff && entry.Address < 0x100000000ULL;
    const bool unused = entry.Type == INTEL_FIT_TYPE_EMPTY;
    if (inImage || !unused) {
        const UModelIndex entryItem = fitEntryItem(table, number);
        const UModelIndex source = entryItem.isValid() ? entryItem : table.item;
        UINT32 field = 0;
        if (!entryItem.isValid())
            field = table.offset + number * (UINT32)sizeof(INTEL_FIT_ENTRY);
        (void)ffsParser->addReference(source, field, sizeof(entry.Address), entry.Address,
                                      ReferenceEncodings::PhysicalAddress);
    }

    ReferenceTarget target;
    if (resolvePhysicalAddress(model, table.image, entry.Address, target)) {
        component.item = target.item;
        parseFitComponent(table, number, target.offset, component);
        model->setFixed(target.item, true);
    }
    else if (inImage) {
        ffsParser->msgError(FitMessages::EntryMissing, usprintf("FIT entry #%u not found in the image", number),
                            table.item);
    }
    else if (!unused) {
        ffsParser->msgError(FitMessages::EntryOutsideImage,
                            usprintf("FIT entry #%u of type %02Xh points to %016" PRIX64
                                     "h, outside of the opened image",
                                     number, (UINT32)entry.Type, entry.Address),
                            table.item);
    }
    return component;
}

void FitParser::parseFitComponent(const FitTable & table, const UINT32 number, const UINT32 localOffset,
                                  FitComponent & component)
{
    const UINT8 type = table.entries[number].Type;
    const UByteArray item = model->full(component.item);
    if (type == INTEL_FIT_TYPE_MICROCODE) {
        (void)parseFitEntryMicrocode(item, localOffset, component.info, component.size);
    }
    else if (type == INTEL_FIT_TYPE_STARTUP_AC_MODULE) {
        UINT32 moduleDwords = 0;
        (void)ByteReader(item).read((UINT64)localOffset + INTEL_ACM_MODULE_SIZE_OFFSET, moduleDwords);
        const UINT64 moduleSize = sizeof(UINT32) * (UINT64)moduleDwords;
        const UByteArray acm = bytesHolding(model, component.item, localOffset, moduleSize);
        (void)parseFitEntryAcm(acm, localOffset, component.item, component.info, component.size);
        ffsParser->addRecoveryPath(component.item, RecoveryPathReasons::Acm);
        acmIndex = component.item;
    }
    else if (type == INTEL_FIT_TYPE_BOOT_GUARD_KEY_MANIFEST) {
        checkedManifest = number == table.checkedKeyManifest;
        (void)parseFitEntryBootGuardKeyManifest(item, localOffset, component.item, component.info, component.size);
        kmIndex = component.item;
        if (checkedManifest)
            checkedKmIndex = component.item;
    }
    else if (type == INTEL_FIT_TYPE_BOOT_GUARD_BOOT_POLICY) {
        checkedManifest = number == table.checkedBootPolicy;
        (void)parseFitEntryBootGuardBootPolicy(item, localOffset, component.item, component.info, component.size);
        if (checkedManifest)
            checkedBpIndex = component.item;
    }
    else if (type == INTEL_FIT_TYPE_PLATFORM_BOOT_POLICY) {
        (void)parseFitEntryPlatformBootPolicy(item, localOffset, component.item, component.info,
                                              component.keyHash);
    }
    else if (INTEL_FIT_TYPE_IS_OEM(type)) {
        parseFitOemComponent(item, localOffset, component);
    }
}

// A platform manufacturer's own types tell nothing, so the bytes have to prove what an entry leads to
void FitParser::parseFitOemComponent(const UByteArray & item, const UINT32 localOffset, FitComponent & component)
{
    // FASR manifests are told by their signature
    if (parseFitEntryFasrManifests(item, localOffset, component.item, component.info) == U_SUCCESS) {
        component.name = UString("FASR manifest");
        component.namedByContents = true;
        return;
    }

    // Microcode updates can get a type of their own, which the processor's load from the FIT skips. Only a whole
    // update that sums to zero is one
    ItemInfo microcodeInfo;
    UINT32 microcodeSize = 0;
    if (parseFitEntryMicrocode(item, localOffset, microcodeInfo, microcodeSize) == U_SUCCESS
        && microcodeSize > 0) {
        const UByteArray update = item.mid(localOffset, microcodeSize);
        if (calculateChecksum32(reinterpret_cast<const UINT32*>(update.constData()), microcodeSize) == 0) {
            component.name = fitEntryTypeToUString(INTEL_FIT_TYPE_MICROCODE);
            component.namedByContents = true;
            component.size = microcodeSize;
            component.info = microcodeInfo;
            return;
        }
    }
    component.info.hex("Local offset", localOffset, 8);
}

// A Platform Boot Policy holds the hash of the key the Key Manifest is signed with
void FitParser::verifyPolicyKeyHashes(std::vector<FitComponent> & components)
{
    for (size_t i = 0; i < components.size() && !bgKmKeyHashSha384.isEmpty(); i++) {
        if (components[i].keyHash.isEmpty())
            continue;
        const bool valid = components[i].keyHash == bgKmKeyHashSha384;
        components[i].info.result("Key hash", valid);
        if (!valid) {
            ffsParser->msgError(
                PlatformBootPolicyMessages::KeyHashDiffers,
                UString("Platform Boot Policy key hash differs from the Key Manifest's public key hash"),
                components[i].item);
        }
    }
}

// An entry of a platform manufacturer at the address and size of a region the checked Boot Policy's PMDA lists is
// named after the region's tag
void FitParser::namePmdaRegions(const FitTable & table, std::vector<FitComponent> & components)
{
    for (size_t i = 1; i < components.size(); i++) {
        const INTEL_FIT_ENTRY & entry = table.entries[i];
        FitComponent & component = components[i];
        size_t region = 0;
        while (region < pmdaRegions.size()
               && (pmdaRegions[region].address != entry.Address || pmdaRegions[region].size != entry.Size)) {
            region++;
        }
        if (!INTEL_FIT_TYPE_IS_OEM(entry.Type) || component.namedByContents || region == pmdaRegions.size())
            continue;

        component.name = UString("PMDA region ") + pmdaRegions[region].tag;
        // A _FBM region starts with a table of ranges, which only its tag tells from other data
        ReferenceTarget target;
        if (pmdaRegions[region].tag == UString("_FBM")
            && resolvePhysicalAddress(model, table.image, entry.Address, target)) {
            addFbmRanges(model->full(target.item), target.offset, entry.Size, component.info);
        }
    }
}

// The items of the entries show what they lead to
void FitParser::showFitComponents(const FitTable & table, const std::vector<FitComponent> & components)
{
    if (!isFitTable(model, table.item))
        return;
    for (UINT32 i = 1; i < (UINT32)components.size(); i++) {
        const UModelIndex entryItem = fitEntryItem(table, i);
        ItemInfo info;
        // Many entries leave out the size, or state another one than their component has
        if (components[i].size != table.entries[i].Size)
            info.size("Component size", components[i].size);
        info.add(components[i].info);
        model->setName(entryItem, components[i].name);
        if (!info.toString().isEmpty())
            model->addInfoLine(entryItem, info.toString());
    }
}

// The startup ACM verifies the Key Manifest, which holds the hash of the key of the Boot Policy
void FitParser::verifyBootGuardChain()
{
    const bool bothChecked = checkedKmIndex.isValid() && checkedBpIndex.isValid();
    if (bothChecked && bgKeyManifestFound && bgBootPolicyFound)
        checkBootPolicyKeyHash(checkedKmIndex, checkedBpIndex);

    if (!bgAcmFound)
        return;
    if (!bgKeyManifestFound) {
        ffsParser->msgInfo(BootGuardMessages::AcmWithoutKeyManifest,
                           UString("Startup ACM found, but KeyManifest is not"), acmIndex);
    }
    else if (!bgBootPolicyFound) {
        ffsParser->msgWarning(BootGuardMessages::KeyManifestWithoutBootPolicy,
                              UString("Startup ACM and Key Manifest found, Boot Policy is not"), kmIndex);
    }
}

// A second boot block, which a top swap exchanges with the one below 4 GB, has a FIT pointer of its own at the
// same offset. It holds the FIT's address, or the one the FIT has after the swap. Shows the pointer that leads to
// this address, if there is one
bool FitParser::showSecondBootBlockPointer(const UModelIndex & index, const UINT32 fitAddress)
{
    const UINT64 limit = 0x100000000ULL;
    const ByteReader reader(ffsParser->openedImage);
    for (UINT64 blockSize = TOP_SWAP_MIN_SIZE; blockSize <= TOP_SWAP_MAX_SIZE; blockSize *= 2) {
        const UINT64 pointerAddress = limit - blockSize - INTEL_FIT_POINTER_OFFSET;
        if (pointerAddress < ffsParser->imageState.addressDiff)
            break;
        UINT32 pointer = 0;
        if (!reader.read(pointerAddress - ffsParser->imageState.addressDiff, pointer))
            continue;
        const bool swapped = (pointer ^ fitAddress) == blockSize && topSwapped(fitAddress, pointer);
        if (pointer != fitAddress && !swapped)
            continue;

        ItemInfo info;
        info.hex("FIT address", fitAddress, 8);
        if (swapped)
            info.hex("FIT address after a top swap", pointer, 8);
        info.hex("Second boot block's FIT pointer", pointer, 8);
        info.hex("  Pointer address", (UINT32)pointerAddress, 8);
        model->addInfoLine(index, info.lines());
        return true;
    }
    return false;
}

void FitParser::findFitRecursive(const UModelIndex & index, UModelIndex & found, UINT32 & fitOffset)
{
    // Sanity check
    if (!index.isValid()) {
        return;
    }

    // Process child items, but take a FIT as a whole. Unpacked data has no address that a FIT pointer could hold
    const bool fitItem = isFitTable(model, index);
    const bool hasAddresses = !model->compressed(index);
    for (int i = 0; i < model->rowCount(index) && !fitItem && hasAddresses; i++) {
        findFitRecursive(index.model()->index(i, 0, index), found, fitOffset);

        if (found.isValid()) {
            // Found it, no need to process further
            return;
        }
    }

    // Check for all FIT signatures in the item, the offsets of which count from its start
    UINT64 fitSignatureValue = INTEL_FIT_SIGNATURE;
    UByteArray fitSignature(reinterpret_cast<const char*>(&fitSignatureValue), sizeof(fitSignatureValue));

    // The second pass found the FIT pointer, at the end of the last VTF or of the image
    UINT32 storedFitAddress = ffsParser->imageState.fitPointer;
    const UByteArray data = model->full(index);
    for (INT32 offset = (INT32)data.indexOf(fitSignature); offset >= 0;
         offset = (INT32)data.indexOf(fitSignature, offset + 1)) {
        // FIT candidate found, calculate its physical address
        UINT32 fitAddress =
            (UINT32)(model->base(index) + (UINT32)ffsParser->imageState.addressDiff + (UINT32)offset);

        // Check FIT address to be stored in the last VTF
        if (fitAddress == storedFitAddress) {
            // Valid FIT table must have at least two entries
            if ((UINT64)data.size() < (UINT64)offset + 2 * sizeof(INTEL_FIT_ENTRY)) {
                ffsParser->msgInfo(FitMessages::CandidateTooSmall,
                                   UString("FIT table candidate found, too small to contain real FIT"), index);
            }
            else {
                // Real FIT found. Other data that looks like a FIT has no such line
                found = index;
                fitOffset = offset;
                model->addInfoLine(found, usprintf("FIT address: %08Xh", fitAddress));
                // The message repeats the info on purpose, as it leads the user to the table
                ffsParser->msgInfo(FitMessages::Found, usprintf("FIT found at address %08Xh", fitAddress), found);
                break;
            }
        }
        else if (model->rowCount(index) == 0 || fitItem) { // Show messages only to leaf items and FITs
            if (showSecondBootBlockPointer(index, fitAddress))
                continue;
            ffsParser->msgInfo(FitMessages::CandidateNotReferenced,
                               UString("FIT table candidate found, but not referenced from the last VTF"), index);
        }
    }
}

USTATUS FitParser::parseFitEntryMicrocode(const UByteArray & microcode, const UINT32 localOffset, ItemInfo & info,
                                          UINT32 & realSize)
{
    const ByteReader reader(microcode);
    INTEL_MICROCODE_HEADER ucodeHeader;
    if (!reader.read(localOffset, ucodeHeader) || !ffsParser->intelMicrocodeHeaderValid(&ucodeHeader)) {
        return U_INVALID_MICROCODE;
    }

    if (!reader.fits(localOffset, ucodeHeader.TotalSize)) {
        return U_INVALID_MICROCODE;
    }

    // Valid microcode found
    info.hex("CPU signature", ucodeHeader.ProcessorSignature, 8);
    info.hex("Revision", ucodeHeader.UpdateRevision, 8);
    info.text("Date",
              usprintf("%02X.%02X.%04X", ucodeHeader.DateDay, ucodeHeader.DateMonth, ucodeHeader.DateYear));
    realSize = ucodeHeader.TotalSize;

    return U_SUCCESS;
}

// Decodes as much of a Platform Boot Policy as images show, and returns the key hash its BTGC element holds
USTATUS FitParser::parseFitEntryPlatformBootPolicy(const UByteArray & policy, const UINT32 localOffset,
                                                   const UModelIndex & parent, ItemInfo & info,
                                                   UByteArray & keyHash)
{
    const ByteReader reader(policy);
    INTEL_PLATFORM_BOOT_POLICY_HEADER header;
    if (!reader.read(localOffset, header)
        || header.TotalSize < sizeof(header)
        || !reader.fits(localOffset, header.TotalSize)) {
        if (!isEmptyFitArea("Platform Boot Policy", policy, localOffset, 0, parent, info))
            ffsParser->msgError(PlatformBootPolicyMessages::TooBig,
                                UString("Platform Boot Policy doesn't fit in its item"), parent);
        return U_INVALID_PARAMETER;
    }

    info.hex("Local offset", localOffset, 8);
    info.size("Total size", header.TotalSize);
    UString policyInfo = usprintf("Platform Boot Policy found at base %Xh\nTotal size: %Xh\n",
                                  model->base(parent) + localOffset, header.TotalSize);
    INTEL_PLATFORM_BOOT_POLICY_ELEMENT element;
    UINT32 offset = sizeof(header);
    while (header.TotalSize - offset >= sizeof(element) && reader.read((UINT64)localOffset + offset, element)) {
        if (element.Size > header.TotalSize - offset - sizeof(element)) {
            ffsParser->msgError(PlatformBootPolicyMessages::ElementTooBig,
                                usprintf("Platform Boot Policy element at %Xh runs past the policy", offset),
                                parent);
            break;
        }
        INTEL_PLATFORM_BOOT_POLICY_BTGC btgc;
        if (element.Signature == INTEL_PLATFORM_BOOT_POLICY_BTGC_SIGNATURE
            && element.Size >= sizeof(btgc)
            && reader.read((UINT64)localOffset + offset + sizeof(element), btgc)) {
            keyHash = UByteArray(reinterpret_cast<const char*>(btgc.KeyHash), sizeof(btgc.KeyHash));
            policyInfo += usprintf("Element: BTGC, data size %Xh\nUnknown: ", element.Size);
            policyInfo += hexBytes(std::string(reinterpret_cast<const char*>(btgc.Unknown), sizeof(btgc.Unknown)));
            policyInfo += UString("\nKey hash (SHA384): ");
            policyInfo += hexBytes(std::string(keyHash.constData(), keyHash.size()));
            policyInfo += "\n";
        }
        else {
            policyInfo += usprintf("Element: %08Xh, data size %Xh\n", element.Signature, element.Size);
        }
        offset += sizeof(element) + element.Size;
    }

    ffsParser->securityInfo += policyInfo + "\n";
    return U_SUCCESS;
}

static UString tcgEventTypeToUString(const UINT32 type)
{
    switch (type) {
        case TCG_EV_NO_ACTION:                  return UString("EV_NO_ACTION");
        case TCG_EV_SEPARATOR:                  return UString("EV_SEPARATOR");
        case TCG_EV_S_CRTM_CONTENTS:            return UString("EV_S_CRTM_CONTENTS");
        case TCG_EV_S_CRTM_VERSION:             return UString("EV_S_CRTM_VERSION");
        case TCG_EV_EFI_PLATFORM_FIRMWARE_BLOB: return UString("EV_EFI_PLATFORM_FIRMWARE_BLOB");
    }
    return usprintf("event type %08Xh", type);
}

// The locality an EV_NO_ACTION event's data starts PCR0 at, or -1 when the data isn't a StartupLocality one
static int startupLocality(const UByteArray & data)
{
    const char signature[] = "StartupLocality";
    if (data.size() != sizeof(signature) + 1 || memcmp(data.constData(), signature, sizeof(signature)) != 0)
        return -1;
    return (UINT8)data.at(sizeof(signature));
}

// The data of an event as text when it is a string, which FASR manifests use to name what an event measures
static UString tcgEventData(const UByteArray & data)
{
    if (data.size() < 2 || data.at(data.size() - 1) != 0)
        return usprintf("data %Xh bytes", (UINT32)data.size());
    for (int i = 0; i < data.size() - 1; i++) {
        if ((UINT8)data.at(i) < 0x20 || (UINT8)data.at(i) > 0x7E)
            return usprintf("data %Xh bytes", (UINT32)data.size());
    }
    return uFromLatin1(data.constData(), data.size() - 1);
}

USTATUS FitParser::parseFitEntryFasrManifests(const UByteArray & item, const UINT32 localOffset,
                                              const UModelIndex & parent, ItemInfo & info)
{
    const ByteReader reader(item);
    FASR_MANIFEST_HEADER header;
    if (!reader.read(localOffset, header) || header.Signature != FASR_MANIFEST_SIGNATURE)
        return U_INVALID_PARAMETER;

    // Each manifest ends with its signature, and the next one starts right after it
    UINT64 start = localOffset;
    UINT32 manifests = 0;
    UINT32 signatureSize = 0;
    while (reader.read(start, header) && header.Signature == FASR_MANIFEST_SIGNATURE) {
        if (header.SignatureOffset < sizeof(header)
            || !reader.read(start + header.SignatureOffset, signatureSize)
            || !reader.fits(start + header.SignatureOffset + sizeof(signatureSize), signatureSize)) {
            ffsParser->msgError(
                FasrMessages::ManifestTooBig,
                usprintf("FASR manifest at %Xh doesn't fit in its item", model->base(parent) + (UINT32)start),
                parent);
            break;
        }
        const UByteArray manifest = item.mid((UINT32)start, header.SignatureOffset);
        if (!parseFasrManifest(manifest, model->base(parent) + (UINT32)start, parent))
            break;
        ffsParser->securityInfo += usprintf("Signature size: %Xh\n\n", signatureSize);
        manifests++;
        start += (UINT64)header.SignatureOffset + sizeof(signatureSize) + signatureSize;
    }

    info.hex("Local offset", localOffset, 8);
    info.number("Manifests", manifests);
    return U_SUCCESS;
}

// The events of a FASR manifest give its PCR values: each event's hash extends its PCR, but for EV_NO_ACTION
// events, of which the StartupLocality one sets PCR0's start value. Only SHA-256 hashes are known to be used
bool FitParser::parseFasrManifest(const UByteArray & manifest, const UINT32 base, const UModelIndex & parent)
{
    const ByteReader reader(manifest);
    FASR_MANIFEST_HEADER header;
    (void)reader.read(0, header);
    UString manifestInfo = usprintf("FASR manifest found at base %Xh\nVersion: %Xh\n", base, header.Version);
    manifestInfo +=
        usprintf("Build time: %04u-%02u-%02u %02u:%02u:%02u\n", header.BuildTime.Year, header.BuildTime.Month,
                 header.BuildTime.Day, header.BuildTime.Hour, header.BuildTime.Minute, header.BuildTime.Second);

    UString eventsInfo;
    std::map<UINT32, UByteArray> pcrs;
    UINT64 offset = header.EventOffset;
    for (UINT32 i = 0; i < header.EventCount; i++) {
        UINT32 pcrIndex = 0, eventType = 0, hashCount = 0, eventSize = 0;
        UINT16 algorithm = 0;
        UINT8 hash[SHA256_HASH_SIZE];
        if (!reader.read(offset, pcrIndex)
            || !reader.read(offset + 4, eventType)
            || !reader.read(offset + 8, hashCount)
            || !reader.read(offset + 12, algorithm)) {
            ffsParser->msgError(FasrMessages::EventTooBig,
                                usprintf("Event %u of the FASR manifest at %Xh doesn't fit in it", i, base),
                                parent);
            return false;
        }
        if (hashCount != 1 || algorithm != TCG_HASH_ALGORITHM_ID_SHA256) {
            ffsParser->msgError(
                FasrMessages::EventHashesUnknown,
                usprintf("Event %u of the FASR manifest at %Xh has hashes other than one SHA-256", i, base),
                parent);
            return false;
        }
        if (!reader.read(offset + 14, hash)
            || !reader.read(offset + 14 + sizeof(hash), eventSize)
            || !reader.fits(offset + 18 + sizeof(hash), eventSize)) {
            ffsParser->msgError(FasrMessages::EventDataTooBig,
                                usprintf("Event %u of the FASR manifest at %Xh doesn't fit in it", i, base),
                                parent);
            return false;
        }
        const UByteArray data = manifest.mid((UINT32)(offset + 18 + sizeof(hash)), eventSize);
        const UByteArray hashBytes(reinterpret_cast<const char*>(hash), sizeof(hash));
        eventsInfo += usprintf("Event %u: PCR%u, ", i, pcrIndex) + tcgEventTypeToUString(eventType);
        eventsInfo += UString(", SHA256: ") + hexBytes(std::string(hashBytes.constData(), sizeof(hash)));
        const int locality = eventType == TCG_EV_NO_ACTION ? startupLocality(data) : -1;
        if (locality >= 0) {
            eventsInfo += usprintf(", StartupLocality %d\n", locality);
            UByteArray start(SHA256_HASH_SIZE, '\x00');
            start[SHA256_HASH_SIZE - 1] = (char)locality;
            pcrs[pcrIndex] = start;
        }
        else {
            eventsInfo += UString(", ") + tcgEventData(data) + UString("\n");
        }
        if (eventType != TCG_EV_NO_ACTION) {
            if (pcrs.find(pcrIndex) == pcrs.end())
                pcrs[pcrIndex] = UByteArray(SHA256_HASH_SIZE, '\x00');
            const UByteArray extended = pcrs[pcrIndex] + hashBytes;
            UINT8 value[SHA256_HASH_SIZE];
            sha256(extended.constData(), (unsigned long)extended.size(), value);
            pcrs[pcrIndex] = UByteArray(reinterpret_cast<const char*>(value), sizeof(value));
        }
        offset += 18 + sizeof(hash) + (UINT64)eventSize;
    }

    // Each PCR value the manifest holds is compared with the one its events give
    offset = header.PcrOffset;
    for (UINT32 i = 0; i < header.PcrCount; i++) {
        UINT32 pcrIndex = 0, hashCount = 0;
        UINT16 algorithm = 0;
        UINT8 hash[SHA256_HASH_SIZE];
        if (!reader.read(offset, pcrIndex)
            || !reader.read(offset + 4, hashCount)
            || !reader.read(offset + 8, algorithm)
            || !reader.read(offset + 10, hash)) {
            ffsParser->msgError(FasrMessages::PcrValueTooBig,
                                usprintf("PCR value %u of the FASR manifest at %Xh doesn't fit in it", i, base),
                                parent);
            return false;
        }
        if (hashCount != 1 || algorithm != TCG_HASH_ALGORITHM_ID_SHA256) {
            ffsParser->msgError(
                FasrMessages::PcrHashesUnknown,
                usprintf("PCR value %u of the FASR manifest at %Xh has hashes other than one SHA-256", i, base),
                parent);
            return false;
        }
        const UByteArray value(reinterpret_cast<const char*>(hash), sizeof(hash));
        manifestInfo += usprintf("PCR%u (SHA256): ", pcrIndex) + hexBytes(std::string(value.constData(), 32));
        const UByteArray replayed = pcrs.count(pcrIndex) ? pcrs[pcrIndex] : UByteArray(SHA256_HASH_SIZE, '\x00');
        if (replayed == value) {
            manifestInfo += UString(", matches its events\n");
        }
        else {
            manifestInfo += UString(", its events give ");
            manifestInfo += hexBytes(std::string(replayed.constData(), replayed.size())) + UString("\n");
            ffsParser->msgError(
                FasrMessages::PcrValueDiffers,
                usprintf("PCR%u of the FASR manifest at %Xh differs from the value its events give", pcrIndex,
                         base),
                parent);
        }
        offset += 10 + sizeof(hash);
    }

    ffsParser->securityInfo += manifestInfo + eventsInfo;
    return true;
}

// What the checks found is shown on the component's own item as well, next to the few fields that item shows
void FitParser::addComponentInfo(const UModelIndex & index, const UString & line)
{
    if (model->type(index) == Types::IntelAcm || model->type(index) == Types::BootGuardManifest)
        model->addInfoLine(index, line);
}

// The chipset, processor and TPM lists of an ACM information table. Their offsets and counts come from the image,
// so a list that doesn't fit ends the text and sets failed
static UString acmInfoLists(kaitai_intel_acm_t::info_table_t* table, bool & failed)
{
    UString info;
    try {
        if (!table->_is_null_chipset_id_list()) {
            const std::vector<std::unique_ptr<kaitai_intel_acm_t::chipset_id_t>>* ids =
                table->chipset_id_list()->chipset_ids();
            info += usprintf("Chipset IDs: %u\n", (UINT32)ids->size());
            for (size_t i = 0; i < ids->size(); i++) {
                const kaitai_intel_acm_t::chipset_id_t* id = ids->at(i).get();
                info += usprintf("Flags: %08Xh, Vendor ID: %04Xh, Device ID: %04Xh, Revision ID: %04Xh\n",
                                 id->flags(), id->vendor_id(), id->device_id(), id->revision_id());
            }
        }
        if (!table->_is_null_processor_id_list()) {
            const std::vector<std::unique_ptr<kaitai_intel_acm_t::processor_id_t>>* ids =
                table->processor_id_list()->processor_ids();
            info += usprintf("Processor IDs: %u\n", (UINT32)ids->size());
            for (size_t i = 0; i < ids->size(); i++) {
                const kaitai_intel_acm_t::processor_id_t* id = ids->at(i).get();
                info += usprintf("FMS: %08Xh, FMS mask: %08Xh, Platform ID: %016" PRIX64
                                 "h, Platform mask: %016" PRIX64 "h\n",
                                 id->fms(), id->fms_mask(), id->platform_id(), id->platform_mask());
            }
        }
        if (!table->_is_null_tpm_info_list()) {
            const kaitai_intel_acm_t::tpm_info_list_t* tpm = table->tpm_info_list();
            info += usprintf("TPM capabilities: %08Xh\nTPM algorithms:", tpm->capabilities());
            for (size_t i = 0; i < tpm->algorithms()->size(); i++)
                info += UString(" ") + tcgAlgorithmToUString(tpm->algorithms()->at(i));
            info += "\n";
        }
    }
    catch (...) {
        failed = true;
    }
    return info;
}

USTATUS FitParser::parseFitEntryAcm(const UByteArray & acm, const UINT32 localOffset, const UModelIndex & parent,
                                    ItemInfo & info, UINT32 & realSize)
{
    try {
        umemstream is(acm.constData(), acm.size());
        is.seekg(localOffset, is.beg);
        kaitai::kstream ks(&is);
        kaitai_intel_acm_t parsed(&ks);
        kaitai_intel_acm_t::header_t* header = parsed.header();

        // ModuleSize counts dwords, and the FIT table shows sizes in bytes, as for microcode updates. A module
        // size past the data the ACM is read from can't be real, and the entry's own size stays then
        const UINT64 moduleSize = (UINT64)header->module_size() * sizeof(UINT32);
        if ((UINT64)localOffset + moduleSize <= (UINT64)acm.size())
            realSize = (UINT32)moduleSize;

        // Check header version to be of a known value
        if (header->header_version() != kaitai_intel_acm_t::KNOWN_HEADER_VERSION_V0_0
            && header->header_version() != kaitai_intel_acm_t::KNOWN_HEADER_VERSION_V3_0
            && header->header_version() != kaitai_intel_acm_t::KNOWN_HEADER_VERSION_V4_0
            && header->header_version() != kaitai_intel_acm_t::KNOWN_HEADER_VERSION_V5_4) {
            ffsParser->msgWarning(
                AcmMessages::HeaderVersionUnknown,
                usprintf("Intel ACM with unknown header version %08Xh found", header->header_version()), parent);
        }

        // Valid ACM found
        info.hex("Local offset", localOffset, 8);
        info.hex("Entry point", header->entry_point(), 8);
        info.hex("ACM SVN", header->acm_svn(), 4);
        info.text("Date",
                  usprintf("%02X.%02X.%04X", header->date_day(), header->date_month(), header->date_year()));

        // Populate ACM info
        UString acmInfo;
        if (header->module_subtype() == kaitai_intel_acm_t::MODULE_SUBTYPE_TXT) {
            acmInfo = "TXT ACM ";
        }
        else if (header->module_subtype() == kaitai_intel_acm_t::MODULE_SUBTYPE_STARTUP) {
            acmInfo = "Startup ACM ";
        }
        else if (header->module_subtype() == kaitai_intel_acm_t::MODULE_SUBTYPE_BOOT_GUARD) {
            acmInfo = "BootGuard ACM ";
        }
        else {
            acmInfo = usprintf("Unknown ACM (%04Xh)", header->module_subtype());
            ffsParser->msgWarning(AcmMessages::SubtypeUnknown,
                                  usprintf("Intel ACM with unknown subtype %04Xh found", header->module_subtype()),
                                  parent);
        }

        acmInfo += usprintf(
            "found at base %Xh\n"
            "Module type: %04Xh\n"
            "Module subtype: %04Xh\n"
            "Header size: %08Xh\n"
            "Header version: %08Xh\n"
            "Chipset ID: %04Xh\n"
            "Flags: %04Xh\n"
            "Module vendor: %04Xh\n"
            "Date: %02X.%02X.%04X\n"
            "Module size: %08Xh\n"
            "ACM SVN: %04Xh\n"
            "SE SVN: %04Xh\n"
            "Code control flags: %08Xh\n"
            "Error entry point: %08Xh\n"
            "GDT max: %08Xh\n"
            "GDT base: %08Xh\n"
            "Segment selector: %08Xh\n"
            "Entry point: %08Xh\n"
            "Key size: %08Xh\n"
            "Scratch space size: %08Xh\n",
            model->base(parent) + localOffset, header->module_type(), header->module_subtype(),
            header->header_size() * (UINT32)sizeof(UINT32), header->header_version(), header->chipset_id(),
            header->flags(), header->module_vendor(), header->date_day(), header->date_month(),
            header->date_year(), header->module_size() * (UINT32)sizeof(UINT32), header->acm_svn(),
            header->se_svn(), header->code_control_flags(), header->error_entry_point(), header->gdt_max(),
            header->gdt_base(), header->segment_sel(), header->entry_point(),
            header->key_size() * (UINT32)sizeof(UINT32), header->scratch_space_size() * (UINT32)sizeof(UINT32));

        // Add the information table, it holds the version of the ACM, which advisories name, and what it runs on
        kaitai_intel_acm_t::body_t* body = parsed.body();
        if (body->has_info()) {
            kaitai_intel_acm_t::info_table_t* table = body->info();
            const std::string revision = table->acm_revision();
            acmInfo +=
                usprintf("ACM information table:\n"
                         "Chipset ACM type: %02Xh\n"
                         "Version: %02Xh\n"
                         "Length: %04Xh\n"
                         "OS SINIT data version: %08Xh\n"
                         "Minimal MLE header version: %08Xh\n"
                         "Capabilities: %08Xh\n"
                         "ACM version: %02Xh\n"
                         "ACM revision: %u.%u.%u\n",
                         table->chipset_acm_type(), table->version(), table->length(),
                         table->os_sinit_data_version(), table->min_mle_header_version(), table->capabilities(),
                         table->acm_version(), (UINT8)revision[0], (UINT8)revision[1], (UINT8)revision[2]);
            bool listsFailed = false;
            acmInfo += acmInfoLists(table, listsFailed);
            if (listsFailed)
                ffsParser->msgError(AcmMessages::InformationTableUnreadable,
                                    UString("Unable to parse the lists of the ACM information table"), parent);
        }

        // Add RsaPublicKey
        const UINT32 exponent =
            header->_is_null_rsa_exponent() ? INTEL_ACM_HARDCODED_RSA_EXPONENT : header->rsa_exponent();
        acmInfo += usprintf("ACM RSA public key exponent: %Xh\n", exponent);
        acmInfo += usprintf("ACM RSA public key:");
        acmInfo += hexBytes(header->rsa_public_key(), true);
        acmInfo += "\n";
        addPublicKey("ACM", rsaPublicKeyPem(header->rsa_public_key(), exponent), parent, acmInfo);

        // Add RsaSignature
        acmInfo += UString("ACM RSA signature:");
        acmInfo += hexBytes(header->rsa_signature(), true);
        acmInfo += "\n";

        // Header versions 4.0 and 5.4 add an XMSS key and signature. The signature's 2692 bytes would take some 84
        // lines per FIT entry, so only its index is shown
        if (!header->_is_null_xmss_public_key()) {
            kaitai_intel_acm_t::xmss_public_key_t* xmssKey = header->xmss_public_key();
            acmInfo += UString("ACM XMSS public key root:") + hexBytes(xmssKey->root(), true) + UString("\n");
            acmInfo += UString("ACM XMSS public key seed:") + hexBytes(xmssKey->seed(), true) + UString("\n");
            acmInfo += usprintf("ACM XMSS signature index: %u\n", header->xmss_signature()->index());
        }
        else if (header->header_version() == kaitai_intel_acm_t::KNOWN_HEADER_VERSION_V4_0
                 || header->header_version() == kaitai_intel_acm_t::KNOWN_HEADER_VERSION_V5_4) {
            ffsParser->msgError(
                AcmMessages::TooSmallForXmss,
                usprintf("Intel ACM header of version %08Xh is too small for its XMSS key and signature",
                         header->header_version()),
                parent);
        }

        ffsParser->securityInfo += acmInfo + "\n";
        bgAcmFound = true;
        return U_SUCCESS;
    }
    catch (...) {
        if (!isEmptyFitArea("ACM", acm, localOffset, realSize, parent, info))
            ffsParser->msgError(AcmMessages::Unreadable, UString("Unable to parse ACM"), parent);
        return U_INVALID_ACM;
    }
}

// The ACM trusts the hashes in a manifest once its signature verifies, so with Boot Guard enabled a manifest with
// an invalid one stops the boot. It runs on one manifest of each kind only (findManifests says which), as a
// crafted FIT can point thousands of entries at one. The modulus is little-endian, the signature big-endian.
// Some manifests are signed with exponent 17, the one older ACMs use, while their key states 10001h
void FitParser::checkManifestSignature(const UString & manifest, const UINT8 mechanism, const UINT32 localOffset,
                                       const UByteArray & signedData, const UINT16 scheme,
                                       const UINT16 hashAlgorithm, const std::string & modulus,
                                       const UINT32 exponent, const std::string & signature,
                                       const UModelIndex & index, UString & info)
{
    const UString label = componentLabel(manifest);
    const std::string key(modulus.rbegin(), modulus.rend());
    const UINT32 exponents[] = { exponent, INTEL_ACM_OLD_RSA_EXPONENT };
    rsa_signature_check check = RSA_SIGNATURE_INVALID;
    UINT32 usedExponent = exponent;
    for (size_t i = 0; i < 2 && check == RSA_SIGNATURE_INVALID; i++) {
        usedExponent = exponents[i];
        check = rsa_check_signature(reinterpret_cast<const UINT8*>(key.data()), (UINT32)key.size(), usedExponent,
                                    reinterpret_cast<const UINT8*>(signature.data()), (UINT32)signature.size(),
                                    scheme, hashAlgorithm, reinterpret_cast<const UINT8*>(signedData.constData()),
                                    (UINT32)signedData.size());
    }
    UINT8 result = IntegrityResults::NotVerified;
    const UString signatureLabel = label + UString(" signature");
    UString value("valid");
    UString type;
    if (check == RSA_SIGNATURE_VALID) {
        result = IntegrityResults::Valid;
        if (usedExponent != exponent)
            value += usprintf(" with exponent %Xh, the key states %Xh", usedExponent, exponent);
    }
    else if (check == RSA_SIGNATURE_INVALID) {
        result = IntegrityResults::Invalid;
        value = UString("invalid");
        ffsParser->msgError(
            BootGuardMessages::ManifestSignatureInvalid,
            UString("Boot Guard ") + manifest + UString(" signature is invalid, opened image may refuse to boot"),
            index);
    }
    else {
        value = UString("not verified, it isn't supported");
        type = usprintf("scheme %04Xh, ", scheme)
            + hashTypeToUString(hashAlgorithm)
            + usprintf(", %u-bit key", (UINT32)modulus.size() * 8);
    }
    ItemInfo line;
    line.phrases(signatureLabel.toLocal8Bit(), value);
    if (!type.isEmpty())
        line.text("Unsupported type", type);
    info += line.toString();
    addComponentInfo(index, line.lines());
    ffsParser->addIntegrity(index, mechanism, hashAlgorithm, result, ++ffsParser->integrityGroups,
                            model->base(index) + localOffset, (UINT32)signedData.size());
}

// The fuses vouch for the Key Manifest's key, and the Key Manifest for the Boot Policy's: it holds the hash of
// that key's modulus, or of both coordinates of an ECC key. Without this link anyone could sign a Boot Policy, so
// the Security tab and the items of both manifests tell whether it holds
void FitParser::checkBootPolicyKeyHash(const UModelIndex & keyManifest, const UModelIndex & bootPolicy)
{
    UString line("Boot policy key hash: ");
    UINT8 hash[SHA384_HASH_SIZE] = { };
    UINT32 hashSize = 0;
    if (bgKmHashAlgorithm == TCG_HASH_ALGORITHM_ID_SHA256) {
        sha256(bgBpKey.constData(), bgBpKey.size(), hash);
        hashSize = SHA256_HASH_SIZE;
    }
    else if (bgKmHashAlgorithm == TCG_HASH_ALGORITHM_ID_SHA384) {
        sha384(bgBpKey.constData(), bgBpKey.size(), hash);
        hashSize = SHA384_HASH_SIZE;
    }
    else if (bgKmHashAlgorithm == TCG_HASH_ALGORITHM_ID_SM3) {
        sm3(bgBpKey.constData(), bgBpKey.size(), hash);
        hashSize = SM3_HASH_SIZE;
    }

    if (bgKmHash.isEmpty()) {
        line += UString("not verified, the manifest has no hash");
    }
    else if (bgBpKey.isEmpty()) {
        line += UString("not verified, the policy has no key");
    }
    else if (hashSize == 0) {
        line += UString("not verified, ") + hashTypeToUString(bgKmHashAlgorithm) + UString(" isn't supported");
    }
    else if (bgKmHash == UByteArray(reinterpret_cast<const char*>(hash), hashSize)) {
        line += UString("valid");
    }
    else {
        line += UString("invalid");
        ffsParser->msgError(
            BootGuardMessages::BootPolicyKeyHashDiffers,
            UString("Boot Policy key hash stored in Key Manifest differs from the hash of the public key "
                    "stored in Boot Policy"),
            bootPolicy);
    }
    ffsParser->securityInfo += UString("Intel BootGuard chain of trust\n") + line + "\n\n";
    addComponentInfo(keyManifest, line);
    addComponentInfo(bootPolicy, line);
}

// What a hash in a key manifest is for, behind the number in the text
static const char* keyManifestUsageName(const UINT64 usage)
{
    switch (usage) {
        case kaitai_intel_keym_v2_t::KM_USAGE_FLAGS_BOOT_POLICY_MANIFEST: return " (boot policy)";
        case kaitai_intel_keym_v2_t::KM_USAGE_FLAGS_FIT_PATCH_MANIFEST:   return " (FIT patch manifest)";
        case kaitai_intel_keym_v2_t::KM_USAGE_FLAGS_ACM_MANIFEST:         return " (ACM manifest)";
        case kaitai_intel_keym_v2_t::KM_USAGE_FLAGS_SDEV:                 return " (SDEV)";
        case kaitai_intel_keym_v2_t::KM_USAGE_FLAGS_PFR_ROOT_KEY:         return " (PFR root key)";
    }
    return "";
}

// What the entry of a Key Manifest shows of it. Both layouts of the manifest are tried one after the other, so
// what the first one left behind goes
static void addKeyManifestInfo(ItemInfo & info, const UINT32 localOffset, const UINT8 version,
                               const UINT8 kmVersion, const UINT8 kmSvn)
{
    info = ItemInfo();
    info.hex("Local offset", localOffset, 8);
    info.hex("Manifest version", version, 2);
    info.hex("KM version", kmVersion, 2);
    info.hex("KM SVN", kmSvn, 2);
}

// The same for the entry of a Boot Policy
static void addBootPolicyInfo(ItemInfo & info, const UINT32 localOffset, const UINT8 version, const UINT8 bpSvn,
                              const UINT8 acmSvn)
{
    info = ItemInfo();
    info.hex("Local offset", localOffset, 8);
    info.hex("Manifest version", version, 2);
    info.hex("BP SVN", bpSvn, 2);
    info.hex("ACM SVN", acmSvn, 2);
}

USTATUS FitParser::parseFitEntryBootGuardKeyManifest(const UByteArray & keyManifest, const UINT32 localOffset,
                                                     const UModelIndex & parent, ItemInfo & info,
                                                     UINT32 & realSize)
{

    // v1
    try {
        umemstream is(keyManifest.constData(), keyManifest.size());
        is.seekg(localOffset, is.beg);
        kaitai::kstream ks(&is);
        kaitai_intel_keym_v1_t parsed(&ks);

        // Valid KM found
        addKeyManifestInfo(info, localOffset, parsed.version(), parsed.km_version(), parsed.km_svn());

        // Populate KM info
        UString kmInfo = usprintf("Intel BootGuard Key manifest found at base %Xh\n"
                                  "Tag: '__KEYM__'\n"
                                  "Version: %02Xh\n"
                                  "KM version: %02Xh\n"
                                  "KM SVN: %02Xh\n"
                                  "KM ID: %02Xh\n",
                                  model->base(parent) + localOffset, parsed.version(), parsed.km_version(),
                                  parsed.km_svn(), parsed.km_id());

        // Add KM hash
        kmInfo += UString("KM hash (") + hashTypeToUString(parsed.km_hash()->hash_algorithm_id()) + "): ";
        kmInfo += hexBytes(parsed.km_hash()->hash(), false, parsed.km_hash()->len_hash());
        kmInfo += "\n";
        if (checkedManifest) {
            bgKmHash = UByteArray(parsed.km_hash()->hash().data(), parsed.km_hash()->hash().size());
            bgKmHashAlgorithm = parsed.km_hash()->hash_algorithm_id();
        }

        // Add Key Signature
        const kaitai_intel_keym_v1_t::key_signature_t* key_signature = parsed.key_signature();
        kmInfo += usprintf("Key manifest key signature:\n"
                           "Version: %02Xh\n"
                           "Key ID: %04Xh\n"
                           "Signature scheme: %04Xh\n",
                           key_signature->version(), key_signature->key_id(), key_signature->sig_scheme());

        // Add PubKey
        kmInfo += usprintf("Key manifest public key exponent: %Xh\n", key_signature->public_key()->exponent());
        kmInfo += usprintf("Key manifest public key:");
        kmInfo += hexBytes(key_signature->public_key()->modulus(), true);
        kmInfo += "\n";
        addPublicKey(
            "Key Manifest",
            rsaPublicKeyPem(key_signature->public_key()->modulus(), key_signature->public_key()->exponent()),
            parent, kmInfo);

        // One of those hashes is what's getting written into Field Programmable Fuses
        // Calculate the hashes of public key modulus only
        UINT8 hash[SHA384_HASH_SIZE] = { };
        sha256(key_signature->public_key()->modulus().data(), key_signature->public_key()->modulus().length(),
               hash);
        kmInfo += usprintf("Key manifest public key hash (modulus only, SHA256): ");
        for (UINT8 i = 0; i < SHA256_HASH_SIZE; i++) {
            kmInfo += usprintf("%02X", hash[i]);
        }
        kmInfo += "\n";
        sha384(key_signature->public_key()->modulus().data(), key_signature->public_key()->modulus().length(),
               hash);
        kmInfo += usprintf("Key manifest public key hash (modulus only, SHA384): ");
        for (UINT8 i = 0; i < SHA384_HASH_SIZE; i++) {
            kmInfo += usprintf("%02X", hash[i]);
        }
        kmInfo += "\n";
        // Calculate the hashes of public key modulus + exponent
        UByteArray dataToHash;
        dataToHash += UByteArray(key_signature->public_key()->modulus().data(),
                                 (UINT32)key_signature->public_key()->modulus().length());
        UINT32 exponent = key_signature->public_key()->exponent();
        dataToHash += UByteArray(reinterpret_cast<const char*>(&exponent), sizeof(exponent));
        sha256(dataToHash.constData(), dataToHash.size(), hash);
        kmInfo += usprintf("Key manifest public key hash (modulus+exponent, SHA256): ");
        for (UINT8 i = 0; i < SHA256_HASH_SIZE; i++) {
            kmInfo += usprintf("%02X", hash[i]);
        }
        kmInfo += "\n";
        sha384(dataToHash.constData(), dataToHash.size(), hash);
        if (checkedManifest)
            bgKmKeyHashSha384 = UByteArray(reinterpret_cast<const char*>(hash), SHA384_HASH_SIZE);
        kmInfo += usprintf("Key manifest public key hash (modulus+exponent, SHA384): ");
        for (UINT8 i = 0; i < SHA384_HASH_SIZE; i++) {
            kmInfo += usprintf("%02X", hash[i]);
        }
        kmInfo += "\n";

        // Add Signature
        kmInfo += UString("Key manifest signature:");
        kmInfo += hexBytes(key_signature->signature()->signature(), true);
        kmInfo += "\n";

        // The key signature ends the manifest, and the manifest before it is signed
        const std::string modulus = key_signature->public_key()->modulus();
        const std::string signature = key_signature->signature()->signature();
        const UINT64 signedEnd = (UINT64)ks.pos() - 17 - modulus.size() - signature.size();
        if (checkedManifest) {
            const UByteArray signedData = keyManifest.mid(localOffset, (int)(signedEnd - localOffset));
            checkManifestSignature("Key Manifest", IntegrityMechanisms::KeyManifestSignature, localOffset,
                                   signedData, key_signature->sig_scheme(),
                                   key_signature->signature()->hash_algorithm_id(), modulus,
                                   key_signature->public_key()->exponent(), signature, parent, kmInfo);
        }

        ffsParser->securityInfo += kmInfo + "\n";
        bgKeyManifestFound = true;
        return U_SUCCESS;
    }
    catch (...) {
        // Do nothing here, will try parsing as v2 next
    }

    // v2
    try {
        umemstream is(keyManifest.constData(), keyManifest.size());
        is.seekg(localOffset, is.beg);
        kaitai::kstream ks(&is);
        kaitai_intel_keym_v2_t parsed(&ks);
        kaitai_intel_keym_v2_t::header_t* header = parsed.header();

        // Valid KM found
        addKeyManifestInfo(info, localOffset, header->version(), parsed.km_version(), parsed.km_svn());

        // Populate KM info
        UString kmInfo = usprintf("Intel BootGuard Key manifest found at base %Xh\n"
                                  "Tag: '__KEYM__'\n"
                                  "Version: %02Xh\n"
                                  "KM version: %02Xh\n"
                                  "KM SVN: %02Xh\n"
                                  "KM ID: %02Xh\n"
                                  "Key signature offset: %04Xh\n"
                                  "FPF hash algorithm ID: %04Xh\n"
                                  "Hash count: %04Xh\n",
                                  model->base(parent) + localOffset, header->version(), parsed.km_version(),
                                  parsed.km_svn(), parsed.km_id(), parsed.key_signature_offset(),
                                  parsed.fpf_hash_algorithm_id(), parsed.num_km_hashes());

        // Add KM hashes
        if (parsed.num_km_hashes() == 0) {
            kmInfo += UString("KM hashes: N/A\n");
            ffsParser->msgError(KeyManifestMessages::WithoutHashes, UString("Key Manifest without KM hashes"),
                                parent);
        }
        else {
            kmInfo += UString("KM hashes:\n");
            for (UINT16 i = 0; i < parsed.num_km_hashes(); i++) {
                const auto & current_km_hash = parsed.km_hashes()->at(i);

                // Add KM hash
                kmInfo += usprintf("Usage flags: %016" PRIX64 "h%s, ", current_km_hash->usage_flags(),
                                   keyManifestUsageName(current_km_hash->usage_flags()))
                    + hashTypeToUString(current_km_hash->hash_algorithm_id())
                    + ": ";
                kmInfo += hexBytes(current_km_hash->hash(), false, current_km_hash->len_hash());
                kmInfo += "\n";

                if (checkedManifest
                    && current_km_hash->usage_flags()
                        == kaitai_intel_keym_v2_t::KM_USAGE_FLAGS_BOOT_POLICY_MANIFEST) {
                    bgKmHash = UByteArray(current_km_hash->hash().data(), current_km_hash->hash().size());
                    bgKmHashAlgorithm = current_km_hash->hash_algorithm_id();
                }
                if (checkedManifest
                    && current_km_hash->usage_flags() == kaitai_intel_keym_v2_t::KM_USAGE_FLAGS_PFR_ROOT_KEY) {
                    ffsParser->pfrRootKeyHash =
                        UByteArray(current_km_hash->hash().data(), current_km_hash->hash().size());
                    ffsParser->pfrRootKeyHashAlgorithm = current_km_hash->hash_algorithm_id();
                }
            }
        }

        // Add Key Signature
        kaitai_intel_keym_v2_t::key_signature_t* key_signature = parsed.key_signature();
        kmInfo += usprintf("Key manifest key signature:\n"
                           "Version: %02Xh\n"
                           "Key ID: %04Xh\n"
                           "Signature scheme: %04Xh\n",
                           key_signature->version(), key_signature->key_id(), key_signature->sig_scheme());

        // An ECC key has coordinates in place of the exponent and modulus, and its signature R and S. The fuses
        // hold the hash of this key, so nothing in the image needs its hashes
        if (key_signature->is_ecc()) {
            const kaitai_intel_keym_v2_t::public_key_t* key = key_signature->public_key();
            const kaitai_intel_keym_v2_t::signature_t* signature = key_signature->signature();
            addEccKeySignature("Key Manifest", key->qx(), key->qy(), key_signature->sig_scheme(),
                               signature->hash_algorithm_id(), signature->r(), signature->s(), parent, kmInfo);
            if (checkedManifest)
                ffsParser->addIntegrity(
                    parent, IntegrityMechanisms::KeyManifestSignature, signature->hash_algorithm_id(),
                    IntegrityResults::NotVerified, ++ffsParser->integrityGroups, model->base(parent) + localOffset,
                    (UINT32)keyManifest.mid(localOffset, parsed.key_signature_offset()).size());
            ffsParser->securityInfo += kmInfo + "\n";
            bgKeyManifestFound = true;
            return U_SUCCESS;
        }

        // Add PubKey
        kmInfo += usprintf("Key manifest public key exponent: %Xh\n", key_signature->public_key()->exponent());
        kmInfo += usprintf("Key manifest public key:");
        kmInfo += hexBytes(key_signature->public_key()->modulus(), true);
        kmInfo += "\n";
        addPublicKey(
            "Key Manifest",
            rsaPublicKeyPem(key_signature->public_key()->modulus(), key_signature->public_key()->exponent()),
            parent, kmInfo);

        // One of those hashes is what's getting written into Field Programmable Fuses
        // Calculate the hashes of public key modulus only
        UINT8 hash[SHA384_HASH_SIZE] = { };
        sha256(key_signature->public_key()->modulus().data(), key_signature->public_key()->modulus().length(),
               hash);
        kmInfo += usprintf("Key manifest public key hash (modulus only, SHA256): ");
        for (UINT8 i = 0; i < SHA256_HASH_SIZE; i++) {
            kmInfo += usprintf("%02X", hash[i]);
        }
        kmInfo += "\n";
        sha384(key_signature->public_key()->modulus().data(), key_signature->public_key()->modulus().length(),
               hash);
        kmInfo += usprintf("Key manifest public key hash (modulus only, SHA384): ");
        for (UINT8 i = 0; i < SHA384_HASH_SIZE; i++) {
            kmInfo += usprintf("%02X", hash[i]);
        }
        kmInfo += "\n";
        // Calculate the hashes of public key modulus + exponent
        UByteArray dataToHash;
        dataToHash += UByteArray(key_signature->public_key()->modulus().data(),
                                 key_signature->public_key()->modulus().length());
        UINT32 exponent = key_signature->public_key()->exponent();
        dataToHash += UByteArray(reinterpret_cast<const char*>(&exponent), sizeof(exponent));
        sha256(dataToHash.constData(), dataToHash.size(), hash);
        kmInfo += usprintf("Key manifest public key hash (modulus+exponent, SHA256): ");
        for (UINT8 i = 0; i < SHA256_HASH_SIZE; i++) {
            kmInfo += usprintf("%02X", hash[i]);
        }
        kmInfo += "\n";
        sha384(dataToHash.constData(), dataToHash.size(), hash);
        if (checkedManifest)
            bgKmKeyHashSha384 = UByteArray(reinterpret_cast<const char*>(hash), SHA384_HASH_SIZE);
        kmInfo += usprintf("Key manifest public key hash (modulus+exponent, SHA384): ");
        for (UINT8 i = 0; i < SHA384_HASH_SIZE; i++) {
            kmInfo += usprintf("%02X", hash[i]);
        }
        kmInfo += "\n";

        // Add Signature
        kmInfo += UString("Key manifest signature:");
        kmInfo += hexBytes(key_signature->signature()->signature(), true);
        kmInfo += "\n";

        if (checkedManifest) {
            const UByteArray signedData = keyManifest.mid(localOffset, parsed.key_signature_offset());
            checkManifestSignature("Key Manifest", IntegrityMechanisms::KeyManifestSignature, localOffset,
                                   signedData, key_signature->sig_scheme(),
                                   key_signature->signature()->hash_algorithm_id(),
                                   key_signature->public_key()->modulus(), key_signature->public_key()->exponent(),
                                   key_signature->signature()->signature(), parent, kmInfo);
        }

        ffsParser->securityInfo += kmInfo + "\n";
        bgKeyManifestFound = true;
        return U_SUCCESS;
    }
    catch (...) {
        if (!isEmptyFitArea("Key Manifest", keyManifest, localOffset, realSize, parent, info))
            ffsParser->msgError(KeyManifestMessages::Unreadable, UString("Unable to parse Key Manifest"), parent);
        return U_INVALID_BOOT_GUARD_KEY_MANIFEST;
    }
}

// Keeps the first key of each kind: images have one ACM and one manifest of each kind, while a crafted FIT can
// point thousands of entries at them. Anyone can sign manifests with a leaked key, and Boot Guard then lets
// any firmware boot
void FitParser::addPublicKey(const UString & kind, const UByteArray & pem, const UModelIndex & index,
                             UString & info)
{
    if (pem.isEmpty())
        return;
    for (size_t i = 0; i < publicKeys.size(); i++) {
        if (publicKeys[i].first == kind)
            return;
    }
    publicKeys.push_back(std::pair<UString, UByteArray>(kind, pem));

    const UString leakedKey = leakedKeyLookup(pem);
    if (!leakedKey.isEmpty()) {
        const UString label = componentLabel(kind) + UString(" public key is leaked");
        ItemInfo line;
        line.phrases(label.toLocal8Bit(), leakedKey);
        info += line.toString();
        addComponentInfo(index, line.lines());
        ffsParser->msgWarning(BootGuardMessages::KeyLeaked,
                              UString("Opened image uses a leaked Boot Guard ")
                                  + kind
                                  + UString(" key (")
                                  + leakedKey
                                  + UString("), rendering its Boot Guard useless"),
                              index);
    }
}

// Intel's ECC keys are the coordinates Qx and Qy, which the key hashes in the KM and in the fuses cover as stored,
// with SM3 on servers. ECDSA and SM2 signatures aren't checked: no image signed with one has turned up to test
// the check against, and a wrong guess at their layout would call valid images unbootable
void FitParser::addEccKeySignature(const UString & manifest, const std::string & qx, const std::string & qy,
                                   const UINT16 scheme, const UINT16 hashAlgorithm, const std::string & r,
                                   const std::string & s, const UModelIndex & index, UString & info)
{
    const UString label = componentLabel(manifest);
    info += label + UString(" public key Qx:") + hexBytes(qx, true) + "\n";
    info += label + UString(" public key Qy:") + hexBytes(qy, true) + "\n";
    addPublicKey(manifest, eccPublicKeyPem(qx, qy, scheme == TCG_SIGNATURE_SCHEME_ID_SM2), index, info);

    const std::string key = qx + qy;
    UINT8 hash[SHA384_HASH_SIZE] = { };
    sha256(key.data(), (unsigned long)key.size(), hash);
    const std::string hashSha256(reinterpret_cast<const char*>(hash), SHA256_HASH_SIZE);
    sha384(key.data(), (unsigned long)key.size(), hash);
    const std::string hashSha384(reinterpret_cast<const char*>(hash), SHA384_HASH_SIZE);
    sm3(key.data(), (unsigned long)key.size(), hash);
    const std::string hashSm3(reinterpret_cast<const char*>(hash), SM3_HASH_SIZE);
    info += label + UString(" public key hash (Qx+Qy, SHA256): ") + hexBytes(hashSha256) + "\n";
    info += label + UString(" public key hash (Qx+Qy, SHA384): ") + hexBytes(hashSha384) + "\n";
    info += label + UString(" public key hash (Qx+Qy, SM3): ") + hexBytes(hashSm3) + "\n";

    info += label + UString(" signature R:") + hexBytes(r, true) + "\n";
    info += label + UString(" signature S:") + hexBytes(s, true) + "\n";
    info += label
        + usprintf(" signature: not verified, it isn't supported\nUnsupported type: scheme %04Xh, ", scheme)
        + hashTypeToUString(hashAlgorithm)
        + usprintf(", %u-bit ECC key\n", (UINT32)qx.size() * 8);
}

USTATUS FitParser::parseFitEntryBootGuardBootPolicy(const UByteArray & bootPolicy, const UINT32 localOffset,
                                                    const UModelIndex & parent, ItemInfo & info, UINT32 & realSize)
{

    // v1
    try {
        umemstream is(bootPolicy.constData(), bootPolicy.size());
        is.seekg(localOffset, is.beg);
        kaitai::kstream ks(&is);
        kaitai_intel_acbp_v1_t parsed(&ks);

        // Valid BPM found
        addBootPolicyInfo(info, localOffset, parsed.version(), parsed.bp_svn(), parsed.acm_svn());

        UString bpInfo = usprintf("Intel BootGuard Boot Policy Manifest found at base %Xh\n"
                                  "Structure ID: '__ACBP__'\n"
                                  "Version: %02Xh\n"
                                  "BPM revision: %02Xh\n"
                                  "BP SVN: %02Xh\n"
                                  "ACM SVN: %02Xh\n"
                                  "NEM data size: %04Xh\n",
                                  model->base(parent) + localOffset, parsed.version(), parsed.bpm_revision(),
                                  parsed.bp_svn(), parsed.acm_svn(), parsed.nem_data_size());

        bpInfo += UString("Boot policy elements:\n");
        for (const auto & element : *parsed.elements()) {
            const auto & element_header = element->header();

            UINT64 structure_id = (UINT64)element_header->structure_id();
            const char* structure_id_bytes = reinterpret_cast<const char*>(&structure_id);

            bpInfo += UString("Structure ID: '")
                + uFromLatin1(structure_id_bytes, sizeof(structure_id))
                + usprintf("'\nVersion: %02Xh\n", element_header->version());

            // IBBS
            if (element->_is_null_ibbs_body() == false) {
                const kaitai_intel_acbp_v1_t::ibbs_body_t* ibbs_body = element->ibbs_body();

                // Valid IBBS element found
                bpInfo += usprintf("Flags: %08Xh\n"
                                   "MCH BAR: %016" PRIX64 "h\n"
                                   "VT-d BAR: %016" PRIX64 "h\n"
                                   "DMA protection base 0: %08Xh\n"
                                   "DMA protection limit 0: %08Xh\n"
                                   "DMA protection base 1: %016" PRIX64 "h\n"
                                   "DMA protection limit 1: %016" PRIX64 "h\n"
                                   "IBB entry point: %08Xh\n"
                                   "IBB segment count: %02Xh\n",
                                   ibbs_body->flags(), ibbs_body->mch_bar(), ibbs_body->vtd_bar(),
                                   ibbs_body->dma_protection_base0(), ibbs_body->dma_protection_limit0(),
                                   ibbs_body->dma_protection_base1(), ibbs_body->dma_protection_limit1(),
                                   ibbs_body->ibb_entry_point(), ibbs_body->num_ibb_segments());

                // Check for non-empty PostIbbHash
                if (ibbs_body->post_ibb_hash()->len_hash() == 0) {
                    bpInfo += UString("Post-IBB hash: N/A\n");
                }
                else {
                    // Add postIbbHash protected range
                    // The v1 hash is 32 bytes long, whatever its length field states
                    const std::string postIbbHashBytes = ibbs_body->post_ibb_hash()->hash();
                    UByteArray postIbbHash(
                        postIbbHashBytes.data(),
                        (int)std::min(postIbbHashBytes.size(), (size_t)ibbs_body->post_ibb_hash()->len_hash()));
                    if (getPaddingType(postIbbHash) == Subtypes::DataPadding) {
                        PROTECTED_RANGE range = { };
                        range.Type = PROTECTED_RANGE_INTEL_BOOT_GUARD_POST_IBB;
                        range.Source = parent;
                        range.AlgorithmId = ibbs_body->post_ibb_hash()->hash_algorithm_id();
                        range.Hash = postIbbHash;
                        if (checkedManifest)
                            ffsParser->protectedRanges.push_back(range);
                    }

                    // Add PostIbbHash
                    bpInfo += UString("Post-IBB hash (")
                        + hashTypeToUString(ibbs_body->post_ibb_hash()->hash_algorithm_id())
                        + "): ";
                    bpInfo += hexBytes(ibbs_body->post_ibb_hash()->hash(), false,
                                       ibbs_body->post_ibb_hash()->len_hash());
                    bpInfo += "\n";
                }

                // Add IbbHash
                bpInfo +=
                    UString("IBB hash (") + hashTypeToUString(ibbs_body->ibb_hash()->hash_algorithm_id()) + "): ";
                bpInfo += hexBytes(ibbs_body->ibb_hash()->hash(), false, ibbs_body->ibb_hash()->len_hash());
                bpInfo += "\n";
                const std::string ibbHashBytes = ibbs_body->ibb_hash()->hash();
                PROTECTED_RANGE ibbHash = { };
                ibbHash.AlgorithmId = ibbs_body->ibb_hash()->hash_algorithm_id();
                const size_t ibbHashSize =
                    std::min((size_t)ibbs_body->ibb_hash()->len_hash(), ibbHashBytes.size());
                ibbHash.Hash = UByteArray(ibbHashBytes.data(), (int)ibbHashSize);
                if (checkedManifest)
                    ffsParser->ibbHashes.push_back(ibbHash);

                // Check for non-empty IbbSegments
                if (ibbs_body->num_ibb_segments() == 0) {
                    bpInfo += UString("IBB segments: N/A\n");
                    ffsParser->msgError(BootPolicyMessages::V1WithoutIbbSegments,
                                        UString("Boot Policy without IBB segments"), parent);
                }
                else {
                    bpInfo += UString("IBB segments:\n");
                    for (UINT8 i = 0; i < ibbs_body->num_ibb_segments(); i++) {
                        const auto & current_segment = ibbs_body->ibb_segments()->at(i);

                        bpInfo += usprintf("Flags: %04Xh, Address: %08Xh, Size: %08Xh\n", current_segment->flags(),
                                           current_segment->base(), current_segment->size());

                        if (current_segment->flags() == kaitai_intel_acbp_v1_t::IBB_SEGMENT_TYPE_IBB
                            && current_segment->base() != 0xFFFFFFFF
                            && current_segment->size() != 0
                            && current_segment->size() != 0xFFFFFFFF) {
                            PROTECTED_RANGE range = { };
                            range.Offset = current_segment->base();
                            range.Size = current_segment->size();
                            range.AlgorithmId = TCG_HASH_ALGORITHM_ID_SHA256;
                            range.Type = PROTECTED_RANGE_INTEL_BOOT_GUARD_IBB;
                            range.Source = parent;
                            if (checkedManifest)
                                ffsParser->protectedRanges.push_back(range);
                        }
                    }
                }
            }
            // PMDA
            else if (element->_is_null_pmda_body() == false) {
                kaitai_intel_acbp_v1_t::pmda_body_t* pmda_body = element->pmda_body();

                // Valid Microsoft PMDA element found
                bpInfo += usprintf("Total size: %04Xh\n"
                                   "Version: %08Xh\n"
                                   "Entry count: %08Xh\n",
                                   pmda_body->total_size(), pmda_body->version(), pmda_body->num_entries());
                if (pmda_body->num_entries() == 0) {
                    bpInfo += UString("PMDA entries: N/A\n");
                }
                else {
                    bpInfo += UString("PMDA entries:\n");
                    // v1 entries
                    if (pmda_body->_is_null_entries_v1() == false) {
                        for (UINT32 i = 0; i < pmda_body->num_entries(); i++) {
                            const auto & current_element = pmda_body->entries_v1()->at(i);

                            // Add element
                            bpInfo += usprintf("Address: %08Xh, Size: %08Xh\n", current_element->base(),
                                               current_element->size());

                            // Add hash
                            bpInfo += "SHA256: ";
                            bpInfo += hexBytes(current_element->hash());
                            bpInfo += "\n";

                            // Add protected range
                            if (current_element->base() != 0xFFFFFFFF
                                && current_element->size() != 0
                                && current_element->size() != 0xFFFFFFFF) {
                                PROTECTED_RANGE range = { };
                                range.Offset = current_element->base();
                                range.Size = current_element->size();
                                range.Type = PROTECTED_RANGE_VENDOR_HASH_MICROSOFT_PMDA;
                                range.Source = parent;
                                range.AlgorithmId = TCG_HASH_ALGORITHM_ID_SHA256;
                                range.Hash = UByteArray(current_element->hash().data(),
                                                        (UINT32)current_element->hash().size());
                                if (checkedManifest)
                                    ffsParser->protectedRanges.push_back(range);
                            }
                        }
                    }
                    // v2 entries
                    else if (pmda_body->_is_null_entries_v2() == false) {
                        for (UINT32 i = 0; i < pmda_body->num_entries(); i++) {
                            const auto & current_element = pmda_body->entries_v2()->at(i);

                            // Add element
                            bpInfo += usprintf("Address: %08Xh, Size: %08Xh\n", current_element->base(),
                                               current_element->size());

                            // Add hash. The v1 hash field is 32 bytes long, and a shorter hash like SHA-1 fills
                            // only the start of it, as the length field states
                            const std::string hashBytes = current_element->hash()->hash();
                            const size_t hashSize =
                                std::min(hashBytes.size(), (size_t)current_element->hash()->len_hash());
                            bpInfo += hashTypeToUString(current_element->hash()->hash_algorithm_id()) + ": ";
                            bpInfo += hexBytes(hashBytes, false, hashSize);
                            bpInfo += "\n";

                            // Add protected range
                            if (current_element->base() != 0xFFFFFFFF
                                && current_element->size() != 0
                                && current_element->size() != 0xFFFFFFFF) {
                                PROTECTED_RANGE range = { };
                                range.Offset = current_element->base();
                                range.Size = current_element->size();
                                range.Type = PROTECTED_RANGE_VENDOR_HASH_MICROSOFT_PMDA;
                                range.Source = parent;
                                range.AlgorithmId = current_element->hash()->hash_algorithm_id();
                                range.Hash = UByteArray(hashBytes.data(), (int)hashSize);
                                if (checkedManifest)
                                    ffsParser->protectedRanges.push_back(range);
                            }
                        }
                    }
                }
            }
            // PMSG
            else if (element->_is_null_pmsg_body() == false) {
                const kaitai_intel_acbp_v1_t::pmsg_body_t* key_signature = element->pmsg_body();
                bpInfo += usprintf("Boot policy key signature:\n"
                                   "Version: %02Xh\n"
                                   "Key ID: %04Xh\n"
                                   "Signature scheme: %04Xh\n",
                                   key_signature->version(), key_signature->key_id(), key_signature->sig_scheme());

                // Add PubKey
                bpInfo +=
                    usprintf("Boot policy public key exponent: %Xh\n", key_signature->public_key()->exponent());
                bpInfo += usprintf("Boot policy public key:");
                bpInfo += hexBytes(key_signature->public_key()->modulus(), true);
                bpInfo += "\n";
                addPublicKey("Boot Policy",
                             rsaPublicKeyPem(key_signature->public_key()->modulus(),
                                             key_signature->public_key()->exponent()),
                             parent, bpInfo);

                // Calculate and add PubKey hashes
                UINT8 hash[SHA384_HASH_SIZE];
                // SHA256
                sha256(key_signature->public_key()->modulus().data(),
                       key_signature->public_key()->modulus().length(), hash);
                bpInfo += UString("Boot policy public key hash (SHA256): ");
                for (UINT8 i = 0; i < SHA256_HASH_SIZE; i++) {
                    bpInfo += usprintf("%02X", hash[i]);
                }
                bpInfo += "\n";
                // SHA384
                sha384(key_signature->public_key()->modulus().data(),
                       key_signature->public_key()->modulus().length(), hash);
                bpInfo += UString("Boot policy public key hash (SHA384): ");
                for (UINT8 i = 0; i < SHA384_HASH_SIZE; i++) {
                    bpInfo += usprintf("%02X", hash[i]);
                }
                bpInfo += "\n";
                if (checkedManifest)
                    bgBpKey = UByteArray(key_signature->public_key()->modulus().data(),
                                         key_signature->public_key()->modulus().size());

                // Add Signature
                bpInfo += UString("Boot policy signature:");
                bpInfo += hexBytes(key_signature->signature()->signature(), true);
                bpInfo += "\n";

                // The PMSG element ends the manifest, and the elements before it are signed
                const std::string modulus = key_signature->public_key()->modulus();
                const std::string signature = key_signature->signature()->signature();
                const UINT64 signedEnd = (UINT64)ks.pos() - 26 - modulus.size() - signature.size();
                if (checkedManifest) {
                    const UByteArray signedData = bootPolicy.mid(localOffset, (int)(signedEnd - localOffset));
                    checkManifestSignature("Boot Policy", IntegrityMechanisms::BootPolicySignature, localOffset,
                                           signedData, key_signature->sig_scheme(),
                                           key_signature->signature()->hash_algorithm_id(), modulus,
                                           key_signature->public_key()->exponent(), signature, parent, bpInfo);
                }
            }
        }

        ffsParser->securityInfo += bpInfo + "\n";
        bgBootPolicyFound = true;
        return U_SUCCESS;
    }
    catch (...) {
        // Do nothing here, will try parsing as v2 next
    }

    // v2
    try {
        umemstream is(bootPolicy.constData(), bootPolicy.size());
        is.seekg(localOffset, is.beg);
        kaitai::kstream ks(&is);
        kaitai_intel_acbp_v2_t parsed(&ks); // This already verified the version to be >= 0x20
        // Valid BPM found
        addBootPolicyInfo(info, localOffset, parsed.version(), parsed.bp_svn(), parsed.acm_svn());

        // Add BP header and body info
        UString bpInfo = usprintf("Intel BootGuard Boot Policy Manifest found at base %Xh\n"
                                  "Structure ID: '__ACBP__'\n"
                                  "Version: %02Xh\n"
                                  "Header specific: %02Xh\n"
                                  "Total size: %04Xh\n"
                                  "Key signature offset: %04Xh\n"
                                  "BPM revision: %02Xh\n"
                                  "BP SVN: %02Xh\n"
                                  "ACM SVN: %02Xh\n"
                                  "NEM data size: %04Xh\n",
                                  model->base(parent) + localOffset, parsed.version(), parsed.header_specific(),
                                  parsed.total_size(), parsed.key_signature_offset(), parsed.bpm_revision(),
                                  parsed.bp_svn(), parsed.acm_svn(), parsed.nem_data_size());

        bpInfo += UString("Boot policy elements:\n");
        for (const auto & element : *parsed.elements()) {
            const kaitai_intel_acbp_v2_t::header_t* element_header = element->header();

            UINT64 structure_id = element_header->structure_id();
            const char* structure_id_bytes = reinterpret_cast<const char*>(&structure_id);

            bpInfo += UString("Structure ID: '")
                + uFromLatin1(structure_id_bytes, sizeof(structure_id))
                + usprintf("'\nVersion: %02Xh\n"
                           "Header specific: %02Xh\n"
                           "Total size: %04Xh\n",
                           element_header->version(), element_header->header_specific(),
                           element_header->total_size());

            // IBBS
            if (element->_is_null_ibbs_body() == false) {
                const kaitai_intel_acbp_v2_t::ibbs_body_t* ibbs_body = element->ibbs_body();

                // Valid IBBS element found
                bpInfo += usprintf("Set number: %02Xh\n"
                                   "PBET value: %02Xh\n"
                                   "Flags: %08Xh\n"
                                   "MCH BAR: %016" PRIX64 "h\n"
                                   "VT-d BAR: %016" PRIX64 "h\n"
                                   "DMA protection base 0: %08Xh\n"
                                   "DMA protection limit 0: %08Xh\n"
                                   "DMA protection base 1: %016" PRIX64 "h\n"
                                   "DMA protection limit 1: %016" PRIX64 "h\n"
                                   "IBB entry point: %08Xh\n"
                                   "IBB hashes size: %02Xh\n"
                                   "IBB hash count: %02Xh\n"
                                   "IBB segment count: %02Xh\n",
                                   ibbs_body->set_number(), ibbs_body->pbet_value(), ibbs_body->flags(),
                                   ibbs_body->mch_bar(), ibbs_body->vtd_bar(), ibbs_body->dma_protection_base0(),
                                   ibbs_body->dma_protection_limit0(), ibbs_body->dma_protection_base1(),
                                   ibbs_body->dma_protection_limit1(), ibbs_body->ibb_entry_point(),
                                   ibbs_body->ibb_digests_size(), ibbs_body->num_ibb_digests(),
                                   ibbs_body->num_ibb_segments());

                // Check for non-empty PostIbbHash
                if (ibbs_body->post_ibb_digest()->len_hash() == 0) {
                    bpInfo += UString("Post-IBB hash: N/A\n");
                }
                else {
                    // Add postIbbHash protected range
                    UByteArray postIbbHash(ibbs_body->post_ibb_digest()->hash().data(),
                                           ibbs_body->post_ibb_digest()->len_hash());
                    const bool noData =
                        isHashOfNoData(ibbs_body->post_ibb_digest()->hash_algorithm_id(), postIbbHash);
                    if (getPaddingType(postIbbHash) == Subtypes::DataPadding && !noData) {
                        PROTECTED_RANGE range = { };
                        range.Type = PROTECTED_RANGE_INTEL_BOOT_GUARD_POST_IBB;
                        range.Source = parent;
                        range.AlgorithmId = ibbs_body->post_ibb_digest()->hash_algorithm_id();
                        range.Hash = postIbbHash;
                        if (checkedManifest)
                            ffsParser->protectedRanges.push_back(range);
                    }

                    // Add PostIbbHash
                    bpInfo += UString("Post-IBB hash (")
                        + hashTypeToUString(ibbs_body->post_ibb_digest()->hash_algorithm_id())
                        + "): ";
                    bpInfo += hexBytes(ibbs_body->post_ibb_digest()->hash(), false,
                                       ibbs_body->post_ibb_digest()->len_hash());
                    bpInfo += noData ? UString(", the hash of no data, no post-IBB range\n") : UString("\n");
                }

                // Check for non-empty ObbHash
                if (ibbs_body->obb_digest() == 0) {
                    bpInfo += UString("OBB hash: N/A\n");
                }
                else {
                    // Add ObbHash
                    bpInfo += UString("OBB hash (")
                        + hashTypeToUString(ibbs_body->obb_digest()->hash_algorithm_id())
                        + "): ";
                    bpInfo +=
                        hexBytes(ibbs_body->obb_digest()->hash(), false, ibbs_body->obb_digest()->len_hash());
                    bpInfo += "\n";

                    // Add ObbHash protected range
                    UByteArray obbHash(ibbs_body->obb_digest()->hash().data(),
                                       ibbs_body->obb_digest()->len_hash());
                    // An empty hash, as policies with the NULL algorithm hold, checks nothing
                    if (!obbHash.isEmpty() && getPaddingType(obbHash) == Subtypes::DataPadding) {
                        PROTECTED_RANGE range = { };
                        range.Type = PROTECTED_RANGE_INTEL_BOOT_GUARD_OBB;
                        range.AlgorithmId = ibbs_body->obb_digest()->hash_algorithm_id();
                        range.Hash = obbHash;
                        range.Source = parent;
                        if (checkedManifest)
                            ffsParser->protectedRanges.push_back(range);

                        // The policy names no OBB range, and a guessed one would free or block the wrong bytes
                        ffsParser->addIntegrity(parent, IntegrityMechanisms::BootGuardObb, range.AlgorithmId,
                                                IntegrityResults::NotVerified, ++ffsParser->integrityGroups, 0, 0);
                    }
                }

                // Check for non-empty IbbHashes
                if (ibbs_body->num_ibb_digests() == 0) {
                    bpInfo += UString("IBB hashes: N/A\n");
                    ffsParser->msgError(BootPolicyMessages::V2WithoutIbbHashes,
                                        UString("Boot Policy without IBB hashes"), parent);
                }
                else {
                    bpInfo += UString("IBB hashes:\n");
                    for (UINT16 i = 0; i < ibbs_body->num_ibb_digests(); i++) {
                        const auto & current_hash = ibbs_body->ibb_digests()->at(i);
                        const std::string hash = current_hash->hash();
                        bpInfo += hashTypeToUString(current_hash->hash_algorithm_id()) + ": ";
                        bpInfo += hexBytes(hash, false, current_hash->len_hash());
                        PROTECTED_RANGE ibbHash = { };
                        ibbHash.AlgorithmId = current_hash->hash_algorithm_id();
                        ibbHash.IbbSet = ibbs_body->set_number();
                        ibbHash.Hash = UByteArray(hash.data(), (int)hash.size());
                        const bool placeholder = isSm3Placeholder(ibbHash.AlgorithmId, ibbHash.Hash);
                        bpInfo += placeholder ? ", a placeholder, not verified\n" : "\n";
                        if (checkedManifest && !placeholder)
                            ffsParser->ibbHashes.push_back(ibbHash);
                    }
                }

                // Check for non-empty IbbSegments
                if (ibbs_body->num_ibb_segments() == 0) {
                    bpInfo += UString("IBB segments: N/A\n");
                    ffsParser->msgError(BootPolicyMessages::V2WithoutIbbSegments,
                                        UString("Boot Policy without IBB segments"), parent);
                }
                else {
                    bpInfo += UString("IBB segments:\n");
                    for (UINT8 i = 0; i < ibbs_body->num_ibb_segments(); i++) {
                        const auto & current_segment = ibbs_body->ibb_segments()->at(i);

                        bpInfo += usprintf("Flags: %04Xh, Address: %08Xh, Size: %08Xh\n", current_segment->flags(),
                                           current_segment->base(), current_segment->size());

                        if (current_segment->flags() == kaitai_intel_acbp_v2_t::IBB_SEGMENT_TYPE_IBB
                            && current_segment->base() != 0xFFFFFFFF
                            && current_segment->size() != 0
                            && current_segment->size() != 0xFFFFFFFF) {
                            PROTECTED_RANGE range = { };
                            range.Offset = current_segment->base();
                            range.Size = current_segment->size();
                            range.Type = PROTECTED_RANGE_INTEL_BOOT_GUARD_IBB;
                            range.Source = parent;
                            range.IbbSet = ibbs_body->set_number();
                            range.AlgorithmId = TCG_HASH_ALGORITHM_ID_SHA256;
                            if (checkedManifest)
                                ffsParser->protectedRanges.push_back(range);
                        }
                    }
                }
            }
            // PMDA
            else if (element->_is_null_pmda_body() == false) {
                kaitai_intel_acbp_v2_t::pmda_body_t* pmda_body = element->pmda_body();

                // Valid Microsoft PMDA element found
                bpInfo += usprintf("Total size: %04Xh\n"
                                   "Version: %08Xh\n"
                                   "Entry count: %08Xh\n",
                                   pmda_body->total_size(), pmda_body->version(), pmda_body->num_entries());

                if (pmda_body->num_entries() == 0) {
                    bpInfo += UString("PMDA entries: N/A\n");
                }
                else if (pmda_body->_is_null_entries_v2() == false) {
                    // Version 2 entries have no entry ID or version
                    bpInfo += UString("PMDA entries:\n");
                    for (UINT32 i = 0; i < pmda_body->num_entries(); i++) {
                        const auto & current_entry = pmda_body->entries_v2()->at(i);
                        const std::string hashBytes = current_entry->hash()->hash();

                        // Add element
                        bpInfo += usprintf("Address: %08Xh, Size: %08Xh\n", current_entry->base(),
                                           current_entry->size());

                        // Add hash
                        bpInfo += hashTypeToUString(current_entry->hash()->hash_algorithm_id()) + ": ";
                        bpInfo += hexBytes(hashBytes);
                        bpInfo += "\n";

                        // Add protected range
                        if (current_entry->base() != 0xFFFFFFFF
                            && current_entry->size() != 0
                            && current_entry->size() != 0xFFFFFFFF) {
                            PROTECTED_RANGE range = { };
                            range.Offset = current_entry->base();
                            range.Size = current_entry->size();
                            range.Type = PROTECTED_RANGE_VENDOR_HASH_MICROSOFT_PMDA;
                            range.Source = parent;
                            range.AlgorithmId = current_entry->hash()->hash_algorithm_id();
                            range.Hash = UByteArray(hashBytes.data(), (int)hashBytes.size());
                            if (checkedManifest)
                                ffsParser->protectedRanges.push_back(range);
                        }
                    }
                }
                else {
                    bpInfo += UString("PMDA entries:\n");
                    for (UINT32 i = 0; i < pmda_body->num_entries(); i++) {
                        const auto & current_entry = pmda_body->entries_v3()->at(i);

                        UINT64 entry_id = current_entry->entry_id();
                        const char* entry_id_bytes = reinterpret_cast<const char*>(&entry_id);

                        // Add element
                        bpInfo += UString("Entry ID: '")
                            + uFromLatin1(entry_id_bytes, 4)
                            + usprintf("', Version: %04Xh, Address: %08Xh, Size: %08Xh\n",
                                       current_entry->version(), current_entry->base(), current_entry->size());

                        // Add hash
                        bpInfo += hashTypeToUString(current_entry->hash()->hash_algorithm_id()) + ": ";
                        bpInfo +=
                            hexBytes(current_entry->hash()->hash(), false, current_entry->hash()->len_hash());
                        bpInfo += "\n";

                        // Add protected range
                        if (current_entry->base() != 0xFFFFFFFF
                            && current_entry->size() != 0
                            && current_entry->size() != 0xFFFFFFFF) {
                            PROTECTED_RANGE range = { };
                            range.Offset = current_entry->base();
                            range.Size = current_entry->size();
                            range.Type = PROTECTED_RANGE_VENDOR_HASH_MICROSOFT_PMDA;
                            range.Source = parent;
                            range.AlgorithmId = current_entry->hash()->hash_algorithm_id();
                            range.Hash = UByteArray(current_entry->hash()->hash().data(),
                                                    current_entry->hash()->hash().size());
                            if (checkedManifest)
                                ffsParser->protectedRanges.push_back(range);
                        }
                        if (checkedManifest) {
                            const PmdaRegion region = { current_entry->base(), current_entry->size(),
                                                        uFromLatin1(entry_id_bytes, 4) };
                            pmdaRegions.push_back(region);
                        }
                    }
                }
            }
            bpInfo += "\n";
        }

        // Add Key Signature
        kaitai_intel_acbp_v2_t::key_signature_t* key_signature = parsed.key_signature();
        bpInfo += usprintf("Boot policy key signature:\n"
                           "Version: %02Xh\n"
                           "Key ID: %04Xh\n"
                           "Signature scheme: %04Xh\n",
                           key_signature->version(), key_signature->key_id(), key_signature->sig_scheme());

        // An ECC key has coordinates in place of the exponent and modulus, and its signature R and S. The Key
        // Manifest holds a hash of this key, which the FIT check compares with these
        if (key_signature->is_ecc()) {
            const kaitai_intel_acbp_v2_t::public_key_t* key = key_signature->public_key();
            const kaitai_intel_acbp_v2_t::signature_t* signature = key_signature->signature();
            addEccKeySignature("Boot Policy", key->qx(), key->qy(), key_signature->sig_scheme(),
                               signature->hash_algorithm_id(), signature->r(), signature->s(), parent, bpInfo);
            if (checkedManifest) {
                const std::string coordinates = key->qx() + key->qy();
                bgBpKey = UByteArray(coordinates.data(), coordinates.size());
                ffsParser->addIntegrity(parent, IntegrityMechanisms::BootPolicySignature,
                                        signature->hash_algorithm_id(), IntegrityResults::NotVerified,
                                        ++ffsParser->integrityGroups, model->base(parent) + localOffset,
                                        (UINT32)bootPolicy.mid(localOffset, parsed.key_signature_offset()).size());
            }
            ffsParser->securityInfo += bpInfo + "\n";
            bgBootPolicyFound = true;
            return U_SUCCESS;
        }

        // Add PubKey
        bpInfo += usprintf("Boot policy public key exponent: %Xh\n", key_signature->public_key()->exponent());
        bpInfo += usprintf("Boot policy public key:");
        bpInfo += hexBytes(key_signature->public_key()->modulus(), true);
        bpInfo += "\n";
        addPublicKey(
            "Boot Policy",
            rsaPublicKeyPem(key_signature->public_key()->modulus(), key_signature->public_key()->exponent()),
            parent, bpInfo);

        // Calculate and add PubKey hashes
        UINT8 hash[SHA384_HASH_SIZE];
        // SHA256
        sha256(key_signature->public_key()->modulus().data(), key_signature->public_key()->modulus().length(),
               hash);
        bpInfo += UString("Boot policy public key hash (SHA256): ");
        for (UINT8 i = 0; i < SHA256_HASH_SIZE; i++) {
            bpInfo += usprintf("%02X", hash[i]);
        }
        bpInfo += "\n";
        // SHA384
        sha384(key_signature->public_key()->modulus().data(), key_signature->public_key()->modulus().length(),
               hash);
        bpInfo += UString("Boot policy public key hash (SHA384): ");
        for (UINT8 i = 0; i < SHA384_HASH_SIZE; i++) {
            bpInfo += usprintf("%02X", hash[i]);
        }
        bpInfo += "\n";
        if (checkedManifest)
            bgBpKey = UByteArray(key_signature->public_key()->modulus().data(),
                                 key_signature->public_key()->modulus().size());

        // Add Signature
        bpInfo += UString("Boot policy signature:");
        bpInfo += hexBytes(key_signature->signature()->signature(), true);
        bpInfo += "\n";
        if (checkedManifest) {
            const UByteArray signedData = bootPolicy.mid(localOffset, parsed.key_signature_offset());
            checkManifestSignature("Boot Policy", IntegrityMechanisms::BootPolicySignature, localOffset,
                                   signedData, key_signature->sig_scheme(),
                                   key_signature->signature()->hash_algorithm_id(),
                                   key_signature->public_key()->modulus(), key_signature->public_key()->exponent(),
                                   key_signature->signature()->signature(), parent, bpInfo);
        }

        ffsParser->securityInfo += bpInfo + "\n";
        bgBootPolicyFound = true;
        return U_SUCCESS;
    }
    catch (...) {
        if (!isEmptyFitArea("Boot Policy", bootPolicy, localOffset, realSize, parent, info))
            ffsParser->msgError(BootPolicyMessages::Unreadable, UString("Unable to parse Boot Policy"), parent);
        return U_INVALID_BOOT_GUARD_BOOT_POLICY;
    }
}
