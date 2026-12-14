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
#include "crypto/rsa.h"
#include "bytereader.h"
#include "formats/intel/intel_acm.h"
#include "formats/intel/intel_boot_guard.h"
#include "formats/intel/intel_boot_policy.h"
#include "formats/intel/intel_key_manifest.h"
#include "formats/intel/intel_microcode.h"
#include "keydatabase.h"


#include <algorithm>
#include <map>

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
    chain = BootGuardChain();
    pmdaRanges.clear();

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
        (void)intelMicrocodeFitInfo(ByteReader(item), localOffset, component.info, component.size);
    }
    else if (type == INTEL_FIT_TYPE_STARTUP_AC_MODULE) {
        UINT32 moduleDwords = 0;
        (void)ByteReader(item).read((UINT64)localOffset + INTEL_ACM_MODULE_SIZE_OFFSET, moduleDwords);
        const UINT64 moduleSize = sizeof(UINT32) * (UINT64)moduleDwords;
        const UByteArray acm = bytesHolding(model, component.item, localOffset, moduleSize);
        if (showIntelAcm(*ffsParser, acm, localOffset, component.item, component.info, component.size)
            == U_SUCCESS)
            bgAcmFound = true;
        else if (!isEmptyFitArea("ACM", acm, localOffset, component.size, component.item, component.info))
            ffsParser->msgError(AcmMessages::Unreadable, UString("Unable to parse ACM"), component.item);
        ffsParser->addRecoveryPath(component.item, RecoveryPathReasons::Acm);
        acmIndex = component.item;
    }
    else if (type == INTEL_FIT_TYPE_BOOT_GUARD_KEY_MANIFEST) {
        const BootGuardManifest place = { component.item, localOffset, number == table.checkedKeyManifest };
        if (showIntelKeyManifest(*ffsParser, item, place, chain, component.info) == U_SUCCESS)
            bgKeyManifestFound = true;
        else if (!isEmptyFitArea("Key Manifest", item, localOffset, component.size, component.item,
                                 component.info))
            ffsParser->msgError(KeyManifestMessages::Unreadable, UString("Unable to parse Key Manifest"),
                                component.item);
        kmIndex = component.item;
        if (place.checked)
            checkedKmIndex = component.item;
    }
    else if (type == INTEL_FIT_TYPE_BOOT_GUARD_BOOT_POLICY) {
        const BootGuardManifest place = { component.item, localOffset, number == table.checkedBootPolicy };
        if (showIntelBootPolicy(*ffsParser, item, place, chain, pmdaRanges, component.info) == U_SUCCESS)
            bgBootPolicyFound = true;
        else if (!isEmptyFitArea("Boot Policy", item, localOffset, component.size, component.item, component.info))
            ffsParser->msgError(BootPolicyMessages::Unreadable, UString("Unable to parse Boot Policy"),
                                component.item);
        if (place.checked)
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
    if (intelMicrocodeFitInfo(ByteReader(item), localOffset, microcodeInfo, microcodeSize) == U_SUCCESS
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
    for (size_t i = 0; i < components.size() && !chain.manifestKeyHash.isEmpty(); i++) {
        if (components[i].keyHash.isEmpty())
            continue;
        const bool valid = components[i].keyHash == chain.manifestKeyHash;
        components[i].info.result("Key hash", valid);
        if (!valid) {
            ffsParser->msgError(
                PlatformBootPolicyMessages::KeyHashDiffers,
                UString("Platform Boot Policy key hash differs from the Key Manifest's public key hash"),
                components[i].item);
        }
    }
}

// An entry of a platform manufacturer at the address and size of a range the checked Boot Policy's PMDA lists is
// named after the range's tag
void FitParser::namePmdaRegions(const FitTable & table, std::vector<FitComponent> & components)
{
    for (size_t i = 1; i < components.size(); i++) {
        const INTEL_FIT_ENTRY & entry = table.entries[i];
        FitComponent & component = components[i];
        size_t number = 0;
        while (number < pmdaRanges.size()
               && (pmdaRanges[number].address != entry.Address || pmdaRanges[number].size != entry.Size)) {
            number++;
        }
        if (!INTEL_FIT_TYPE_IS_OEM(entry.Type) || component.namedByContents || number == pmdaRanges.size())
            continue;

        component.name = UString("PMDA region ") + pmdaRanges[number].tag;
        // A _FBM region starts with a table of ranges, which only its tag tells from other data
        ReferenceTarget target;
        if (pmdaRanges[number].tag == UString("_FBM")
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
        verifyBootPolicyKeyHash(*ffsParser, chain, checkedKmIndex, checkedBpIndex);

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
