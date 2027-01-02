/* intel_fit.cpp

 Copyright (c) 2022, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of the firmware interface table (FIT) and of what its entries lead to.
 */

#include "intel_fit.h"

#include <algorithm>
#include <cstring>
#include <set>

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../records.h"
#include "../../resolver.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"
#include "../misc/fasr_manifest.h"
#include "../uefi/uefi_volume.h"
#include "intel_acm.h"
#include "intel_boot_guard.h"
#include "intel_boot_policy.h"
#include "intel_fsp.h"
#include "intel_key_manifest.h"
#include "intel_microcode.h"
#include "intel_platform_boot_policy.h"

// The FIT the processor reads: the item it is in, its offset there, and the entries with the header in front.
// The checks of Boot Guard run on the manifests of the two entries numbered here, or on none for 0
struct FitTable {
    UModelIndex image;
    UModelIndex item;
    UINT32 offset;
    std::vector<INTEL_FIT_ENTRY> entries;
    UINT32 checkedKeyManifest;
    UINT32 checkedBootPolicy;
};

// What an entry leads to: the item there, its name if it tells more than the entry's type, its size and main
// fields, and the key hash in it if it is a Platform Boot Policy
struct FitComponent {
    UModelIndex item;
    UString name;
    bool namedByContents;
    UINT32 size;
    ItemInfo info;
    UByteArray keyHash;
};

// The parts of Boot Guard among the components, each with the last item that could be read, and what they say of
// each other and of the rest of the image
struct FitBootGuard {
    UModelIndex acm;
    UModelIndex keyManifest;
    UModelIndex checkedKeyManifest;
    UModelIndex bootPolicy;
    UModelIndex checkedBootPolicy;
    BootGuardChain chain;
    // Their tags name the entries of the platform manufacturer that point there
    std::vector<IntelPmdaRange> pmdaRanges;
};

UString intelFitEntryTypeName(const UINT8 type)
{
    switch (type & ~INTEL_FIT_CHECKSUM_VALID_BIT) {
        case INTEL_FIT_TYPE_HEADER:                     return UString("FIT Header");
        case INTEL_FIT_TYPE_MICROCODE:                  return UString("Microcode");
        case INTEL_FIT_TYPE_STARTUP_AC_MODULE:          return UString("Startup ACM");
        case INTEL_FIT_TYPE_DIAG_AC_MODULE:             return UString("Diagnostic ACM");
        case INTEL_FIT_TYPE_PLATFORM_BOOT_POLICY:       return UString("Platform Boot Policy");
        case INTEL_FIT_TYPE_FIT_RESET_STATE:            return UString("FIT Reset State");
        case INTEL_FIT_TYPE_BIOS_STARTUP_MODULE:        return UString("BIOS Startup Module");
        case INTEL_FIT_TYPE_TPM_POLICY:                 return UString("TPM Policy");
        case INTEL_FIT_TYPE_BIOS_POLICY:                return UString("BIOS Policy");
        case INTEL_FIT_TYPE_TXT_POLICY:                 return UString("TXT Policy");
        case INTEL_FIT_TYPE_BOOT_GUARD_KEY_MANIFEST:    return UString("Boot Guard Key Manifest");
        case INTEL_FIT_TYPE_BOOT_GUARD_BOOT_POLICY:     return UString("Boot Guard Boot Policy");
        case INTEL_FIT_TYPE_FSP_BOOT_MANIFEST:          return UString("FSP Boot Manifest");
        case INTEL_FIT_TYPE_CSE_SECURE_BOOT:            return UString("CSE SecureBoot Settings");
        case INTEL_FIT_TYPE_VAB_PROVISIONING_TABLE:     return UString("VAB Provisioning Table");
        case INTEL_FIT_TYPE_VAB_KEY_MANIFEST:           return UString("VAB Key Manifest");
        case INTEL_FIT_TYPE_VAB_IMAGE_MANIFEST:         return UString("VAB Image Manifest");
        case INTEL_FIT_TYPE_VAB_IMAGE_HASH_DESCRIPTORS: return UString("VAB Image Hash Descriptors");
        case INTEL_FIT_TYPE_SACM_DEBUG_RECORD:          return UString("SACM Debug Record");
        case INTEL_FIT_TYPE_ACM_FEATURE_POLICY:         return UString("ACM Feature Policy");
        case INTEL_FIT_TYPE_SCRTM_ERROR_RECORD:         return UString("SCRTM Error Record");
        case INTEL_FIT_TYPE_JMP_DEBUG_POLICY:           return UString("JMP Debug Policy");
        case INTEL_FIT_TYPE_EMPTY:                      return UString("Empty");
    }

    const UINT8 number = type & (UINT8)~INTEL_FIT_CHECKSUM_VALID_BIT;
    if (INTEL_FIT_TYPE_IS_OEM(number))
        return usprintf("Platform Manufacturer %02Xh", number);
    return usprintf("Unknown %02Xh", number);
}

// The signature stands in code that searches for a FIT as well. The checksum proves nothing: real tables have it
// wrong, or say that they have none
UINT32 intelFitSize(RawAreaSearch & search, const UINT32 offset)
{
    INTEL_FIT_ENTRY header;
    std::vector<INTEL_FIT_ENTRY> entries;
    if (!search.reader.read(offset, header) || header.Address != INTEL_FIT_SIGNATURE)
        return 0;
    const bool isHeader = header.Version == INTEL_FIT_HEADER_VERSION && header.Type == INTEL_FIT_TYPE_HEADER;
    if (!isHeader || header.Size < 2 || header.Size > INTEL_FIT_MAX_ENTRIES)
        return 0;
    if (!search.reader.readArray(offset, header.Size, entries))
        return 0;
    // Only the first entry is a header
    for (size_t i = 1; i < entries.size(); i++) {
        if (entries[i].Type == INTEL_FIT_TYPE_HEADER)
            return 0;
    }
    return (UINT32)(entries.size() * sizeof(INTEL_FIT_ENTRY));
}

// Whether a policy's entry has an index and the I/O ports to reach it in place of the address
static bool hasIndexAndPorts(const INTEL_FIT_ENTRY & entry)
{
    const bool isPolicy = entry.Type == INTEL_FIT_TYPE_TXT_POLICY || entry.Type == INTEL_FIT_TYPE_TPM_POLICY;
    return isPolicy && entry.Version == INTEL_FIT_POLICY_VERSION_INDEX_IO;
}

// An entry that was reserved for a component and never filled in. Its type still says what it was meant for
static bool isEmptyEntry(const INTEL_FIT_ENTRY & entry)
{
    return entry.Type != INTEL_FIT_TYPE_EMPTY && entry.Address == 0 && entry.Size == 0;
}

static ItemInfo entryInfo(const INTEL_FIT_ENTRY & entry)
{
    const char* const addressLabel = hasIndexAndPorts(entry) ? "Index and I/O ports" : "Address";
    ItemInfo info;
    info.hex("Type", entry.Type, 2);
    info.hex(addressLabel, entry.Address, 16);
    info.size("Size", entry.Size);
    info.hex("Version", entry.Version, 4);
    if (entry.ChecksumValid)
        info.hex("Checksum", entry.Checksum, 2);
    else
        info.text("Checksum", usprintf("%02Xh, not used", entry.Checksum));
    return info;
}

USTATUS parseIntelFit(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                      const UModelIndex & parent)
{
    const UINT32 entrySize = sizeof(INTEL_FIT_ENTRY);
    std::vector<INTEL_FIT_ENTRY> entries;
    if (!ByteReader(data).readArray(0, data.size() / entrySize, entries) || entries.empty())
        return U_INVALID_FIT;

    const INTEL_FIT_ENTRY & header = entries[0];
    const UINT8 sum = calculateChecksum8(reinterpret_cast<const UINT8*>(data.constData()), (UINT32)data.size());
    ItemInfo info;
    info.number("Entry count", entries.size() - 1);
    info.hex("Version", header.Version, 4);
    if (header.ChecksumValid)
        info.checksum("Checksum", header.Checksum, (UINT8)(header.Checksum + sum), 2);
    else
        info.text("Checksum", usprintf("%02Xh, not used", header.Checksum));
    const UModelIndex table =
        context.model->addItem(localOffset, Types::IntelFit, 0, UString("FIT"), UString(), info.toString(),
                               data.left(entrySize), data.mid(entrySize), UByteArray(), parent);
    for (size_t i = 1; i < entries.size(); i++) {
        const UINT32 offset = (UINT32)i * entrySize;
        context.model->addItem(offset, Types::IntelFitEntry, 0, intelFitEntryTypeName(entries[i].Type), UString(),
                               entryInfo(entries[i]).toString(), data.mid(offset, entrySize), UByteArray(),
                               UByteArray(), table);
    }
    return U_SUCCESS;
}

// The item of an entry. A table that is damaged has none, and then its entries have no items either
static UModelIndex entryItem(const TreeModel* model, const FitTable & table, const UINT32 number)
{
    if (model->type(table.item) != Types::IntelFit)
        return UModelIndex();
    return model->index((int)number - 1, 0, table.item);
}

// The FIT pointer of a second boot block
struct SecondFitPointer {
    UINT32 value;
    UINT64 address;  // Of the pointer itself
    UINT32 swapSize; // Of a boot block, if the value is for after a top swap, or else 0
    UINT32 blockSize;
};

// A second boot block, which a top swap exchanges with the one below 4 GB, has a FIT pointer of its own at the
// same offset. It holds the FIT's address, or the one the FIT has after the swap. Finds the pointer that leads to
// this address, if there is one
static bool findSecondPointer(const ParserContext & context, const UINT32 fitAddress, SecondFitPointer & found)
{
    const ByteReader reader(context.openedImage);
    const UINT64 addressDiff = context.imageState.addressDiff;
    for (UINT64 blockSize = TOP_SWAP_MIN_SIZE; blockSize <= TOP_SWAP_MAX_SIZE; blockSize *= 2) {
        const UINT64 pointerAddress = 0x100000000ULL - blockSize - INTEL_FIT_POINTER_OFFSET;
        if (pointerAddress < addressDiff)
            break;
        UINT32 pointer = 0;
        if (!reader.read(pointerAddress - addressDiff, pointer))
            continue;
        const bool swapped = (pointer ^ fitAddress) == blockSize && topSwapped(fitAddress, pointer);
        if (pointer != fitAddress && !swapped)
            continue;
        found.value = pointer;
        found.address = pointerAddress;
        found.swapSize = swapped ? (UINT32)blockSize : 0;
        found.blockSize = (UINT32)blockSize;
        return true;
    }
    return false;
}

static bool showSecondBootBlockPointer(ParserContext & context, const UModelIndex & index, const UINT32 fitAddress)
{
    SecondFitPointer pointer = { };
    if (!findSecondPointer(context, fitAddress, pointer))
        return false;
    ItemInfo info;
    info.hex("FIT address", fitAddress, 8);
    if (pointer.swapSize != 0)
        info.hex("FIT address after a top swap", pointer.value, 8);
    info.hex("Second boot block's FIT pointer", pointer.value, 8);
    info.hex("  Pointer address", (UINT32)pointer.address, 8);
    context.model->addInfoLine(index, info.lines());
    return true;
}

// Looks for the FIT in an item and in those below it
static void findFit(ParserContext & context, const UModelIndex & index, FitTable & table)
{
    const TreeModel* model = context.model;
    // A FIT is taken as a whole. Unpacked data has no address that a FIT pointer could hold
    const bool isTable = model->type(index) == Types::IntelFit;
    const bool hasAddresses = !model->compressed(index);
    for (int i = 0; i < model->rowCount(index) && !isTable && hasAddresses; i++) {
        findFit(context, model->index(i, 0, index), table);
        if (table.item.isValid())
            return;
    }

    const LE_UINT64 value = INTEL_FIT_SIGNATURE;
    const UByteArray signature(reinterpret_cast<const char*>(&value), sizeof(value));
    const UByteArray data = model->full(index);
    for (int offset = (int)data.indexOf(signature); offset >= 0;
         offset = (int)data.indexOf(signature, offset + 1)) {
        const UINT32 address =
            (UINT32)(model->base(index) + (UINT32)context.imageState.addressDiff + (UINT32)offset);
        if (address == context.imageState.fitPointer) {
            // The header and at least one entry
            if (!ByteReader(data).fits(offset, 2 * sizeof(INTEL_FIT_ENTRY))) {
                context.msgInfo(FitMessages::CandidateTooSmall,
                                UString("FIT table candidate found, too small to contain real FIT"), index);
                continue;
            }
            table.item = index;
            table.offset = (UINT32)offset;
            // A FIT that no pointer leads to has no such line. The message repeats the info on purpose, as it
            // leads the user to the table
            context.model->addInfoLine(index, usprintf("FIT address: %08Xh", address));
            context.msgInfo(FitMessages::Found, usprintf("FIT found at address %08Xh", address), index);
            return;
        }
        // The items above the one with the signature have it too, and say nothing
        const bool isLowest = model->rowCount(index) == 0 || isTable;
        if (isLowest && !showSecondBootBlockPointer(context, index, address)) {
            context.msgInfo(FitMessages::CandidateNotReferenced,
                            UString("FIT table candidate found, but not referenced from the last VTF"), index);
        }
    }
}

// Some build tools calculate the checksum before they set the ChecksumValid bit. The message says so, as such a
// table differs from a corrupted one
static void verifyFitChecksum(ParserContext & context, const FitTable & table)
{
    const INTEL_FIT_ENTRY & header = table.entries[0];
    const UINT32 size = (UINT32)(table.entries.size() * sizeof(INTEL_FIT_ENTRY));
    const UINT8* bytes = reinterpret_cast<const UINT8*>(table.entries.data());
    const UINT8 computed = (UINT8)(header.Checksum + calculateChecksum8(bytes, size));
    if (!header.ChecksumValid || computed == header.Checksum)
        return;

    const UINT8 computedWithBitClear = (UINT8)(computed + INTEL_FIT_CHECKSUM_VALID_BIT);
    if (computedWithBitClear == header.Checksum) {
        context.msgError(FitMessages::ChecksumInvalidBitClear,
                         usprintf("Invalid FIT table checksum %02Xh, should be %02Xh, it was calculated with the "
                                  "ChecksumValid bit clear",
                                  header.Checksum, computed),
                         table.item);
        return;
    }
    context.msgError(FitMessages::ChecksumInvalid,
                     usprintf("Invalid FIT table checksum %02Xh, should be %02Xh", header.Checksum, computed),
                     table.item);
}

// The manifest an entry leads to, as large as its own structures say. The size in the entry could be wrong, and
// hide a difference
static UByteArray listedManifest(ParserContext & context, const ReferenceTarget & target, const UINT32 listedSize)
{
    const UByteArray data = context.model->full(target.item);
    RawAreaSearch search(context, data, target.item);
    RawAreaItem item;
    UINT32 size = listedSize;
    if (rawAreaFormats.startAt(search, target.offset, item))
        size = item.size;
    return data.mid((int)target.offset, (int)size);
}

// A FIT lists one manifest of each kind, so more than one is a fault of the image. Which of several the ACM and
// CSME take is up to them, so the checks run on the first found in the image when all found have the same bytes,
// and on none when they differ. Returns the number of the entry they run on
static UINT32 findCheckedManifest(ParserContext & context, const FitTable & table, const UINT8 type,
                                  const UINT32 message, const char* manifests)
{
    const std::vector<INTEL_FIT_ENTRY> & entries = table.entries;
    UINT32 count = 0;
    UINT32 checked = 0;
    bool differ = false;
    ReferenceTarget first = { UModelIndex(), 0 };
    UByteArray firstBytes;
    for (UINT32 i = 1; i < (UINT32)entries.size() && entries[i].Type != INTEL_FIT_TYPE_HEADER; i++) {
        if (entries[i].Type != type)
            continue;
        count++;
        ReferenceTarget target;
        if (entries[i].Address == INTEL_FIT_ADDRESS_PLACEHOLDER
            || !resolvePhysicalAddress(context.model, table.image, entries[i].Address, target))
            continue;
        const bool samePlace = checked != 0 && target.item == first.item && target.offset == first.offset;
        if (samePlace || differ)
            continue;
        const UByteArray bytes = listedManifest(context, target, entries[i].Size);
        if (checked == 0) {
            checked = i;
            first = target;
            firstBytes = bytes;
        }
        else {
            differ = bytes != firstBytes;
        }
    }
    if (count > 1) {
        UString text = usprintf("The FIT lists %u %s where one is allowed", count, manifests);
        if (differ)
            text += UString(", and they differ, so none is checked");
        context.msgError(message, text, table.item);
    }
    return differ ? 0 : checked;
}

// Reads the entries of the table that was found, and verifies what the table says of itself
static bool readFit(ParserContext & context, FitTable & table)
{
    const UByteArray data = context.model->full(table.item);
    const ByteReader reader(data);
    INTEL_FIT_ENTRY header;
    if (!reader.read(table.offset, header) || !reader.fits(table.offset, (UINT64)header.Size * sizeof(header))) {
        context.msgError(FitMessages::TableTooBig, UString("Not enough space to contain the whole FIT table"),
                         table.item);
        return false;
    }
    if (header.Size > INTEL_FIT_MAX_ENTRIES) {
        context.msgError(FitMessages::TooManyEntries,
                         usprintf("The FIT counts %u entries, at most %u are followed", (UINT32)header.Size,
                                  INTEL_FIT_MAX_ENTRIES),
                         table.item);
        return false;
    }
    (void)reader.readArray(table.offset, header.Size, table.entries);
    if (table.entries.empty()) {
        context.msgError(FitMessages::HeaderSizeZero, UString("FIT header size is 0"), table.item);
        return false;
    }
    verifyFitChecksum(context, table);
    if (header.Type != INTEL_FIT_TYPE_HEADER) {
        context.msgError(FitMessages::HeaderTypeInvalid, UString("Invalid FIT header type"), table.item);
        return false;
    }
    return true;
}

// An entry can point at the area a manifest or an ACM would take while the image holds none there, only FFh or
// 00h, and then this says so. Other data can follow an area shorter than 1000h bytes. No more than that and no
// byte past the item's end is read, so that many entries pointing at one large area cost little
static bool isEmptyArea(ParserContext & context, const char* kind, const UByteArray & data,
                        const UINT32 localOffset, FitComponent & component)
{
    if (localOffset >= (UINT32)data.size())
        return false;
    const UINT32 limit = 0x1000;
    const UINT32 size = component.size > 0 ? std::min(component.size, limit) : limit;
    const UINT32 emptyByte = uniformByte(data.mid((int)localOffset, (int)size));
    if (emptyByte != ERASED_BYTE && emptyByte != 0x00)
        return false;
    component.info = ItemInfo();
    component.info.hex("Local offset", localOffset, 8);
    component.info.text("Area", usprintf("empty (%02Xh)", emptyByte));
    const UINT32 base = context.model->base(component.item) + localOffset;
    context.msgWarning(FitMessages::AreaEmpty,
                       usprintf("%s area at base %Xh is empty (%02Xh)", kind, base, emptyByte), component.item);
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
    while (start + offset + size > model->fullSize(holder)) {
        if (!model->inImage(holder) || !holder.parent().isValid())
            break;
        start += model->base(holder) - model->base(holder.parent());
        holder = holder.parent();
    }
    return model->full(holder).mid((UINT32)start);
}

// Images without an ACM can still have the entry, which leads to the start of a volume or to the FIT itself then
static bool leadsToOtherThanAcm(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                                FitComponent & component)
{
    const ByteReader reader(data);
    UINT32 volumeSignature = 0;
    UINT64 fitSignature = 0;
    (void)reader.read((UINT64)localOffset + EFI_FV_SIGNATURE_OFFSET, volumeSignature);
    (void)reader.read(localOffset, fitSignature);
    const char* found = NULL;
    if (volumeSignature == EFI_FV_SIGNATURE)
        found = "a volume";
    else if (fitSignature == INTEL_FIT_SIGNATURE)
        found = "a FIT";
    if (found == NULL)
        return false;
    component.info = ItemInfo();
    component.info.hex("Local offset", localOffset, 8);
    component.info.text("Area", usprintf("%s, no ACM", found));
    context.msgWarning(FitMessages::AcmMissing,
                       usprintf("ACM entry of the FIT leads to %s at base %Xh, and there is no ACM", found,
                                context.model->base(component.item) + localOffset),
                       component.item);
    return true;
}

static void followAcm(ParserContext & context, const UINT32 localOffset, FitComponent & component,
                      FitBootGuard & bootGuard)
{
    const UByteArray item = context.model->full(component.item);
    UINT32 moduleDwords = 0;
    (void)ByteReader(item).read((UINT64)localOffset + INTEL_ACM_MODULE_SIZE_OFFSET, moduleDwords);
    const UINT64 moduleSize = sizeof(UINT32) * (UINT64)moduleDwords;
    const UByteArray data = bytesHolding(context.model, component.item, localOffset, moduleSize);
    if (showIntelAcm(context, data, localOffset, component.item, component.info, component.size) == U_SUCCESS)
        bootGuard.acm = component.item;
    else if (!isEmptyArea(context, "ACM", data, localOffset, component)
             && !leadsToOtherThanAcm(context, data, localOffset, component))
        context.msgError(AcmMessages::Unreadable, UString("Unable to parse ACM"), component.item);
    context.addRecoveryPath(component.item, RecoveryPathReasons::Acm);
}

static void followKeyManifest(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                              const bool checked, FitComponent & component, FitBootGuard & bootGuard)
{
    const BootGuardManifest place = { component.item, localOffset, checked };
    if (showIntelKeyManifest(context, data, place, bootGuard.chain, component.info) == U_SUCCESS) {
        bootGuard.keyManifest = component.item;
        if (checked)
            bootGuard.checkedKeyManifest = component.item;
    }
    else if (!isEmptyArea(context, "Key Manifest", data, localOffset, component)) {
        context.msgError(KeyManifestMessages::Unreadable, UString("Unable to parse Key Manifest"), component.item);
    }
}

static void followBootPolicy(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                             const bool checked, FitComponent & component, FitBootGuard & bootGuard)
{
    const BootGuardManifest place = { component.item, localOffset, checked };
    if (showIntelBootPolicy(context, data, place, bootGuard.chain, bootGuard.pmdaRanges, component.info)
        == U_SUCCESS) {
        bootGuard.bootPolicy = component.item;
        if (checked)
            bootGuard.checkedBootPolicy = component.item;
    }
    else if (!isEmptyArea(context, "Boot Policy", data, localOffset, component)) {
        context.msgError(BootPolicyMessages::Unreadable, UString("Unable to parse Boot Policy"), component.item);
    }
}

static void followPlatformBootPolicy(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                                     FitComponent & component)
{
    const USTATUS result =
        showIntelPlatformBootPolicy(context, data, localOffset, component.item, component.info, component.keyHash);
    if (result != U_SUCCESS && !isEmptyArea(context, "Platform Boot Policy", data, localOffset, component)) {
        context.msgError(PlatformBootPolicyMessages::TooBig,
                         UString("Platform Boot Policy doesn't fit in its item"), component.item);
    }
}

// The manifest is an item of its own, which has the results of its checks
static void followFspManifest(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                              FitComponent & component)
{
    if (showIntelFspManifest(data, localOffset, component.info) != U_SUCCESS
        && !isEmptyArea(context, "FSP Boot Manifest", data, localOffset, component)) {
        context.msgError(FspMessages::ManifestUnreadable, UString("Unable to parse FSP Boot Manifest"),
                         component.item);
    }
}

// A platform manufacturer's own types tell nothing, so the bytes have to prove what an entry leads to
static void followOemEntry(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                           FitComponent & component)
{
    // FASR manifests are told by their signature
    if (showFasrManifests(context, data, localOffset, component.item, component.info) == U_SUCCESS) {
        component.name = UString("FASR manifest");
        component.namedByContents = true;
        return;
    }

    // Microcode updates can get a type of their own, which the processor's load from the FIT skips. Only a whole
    // update that sums to zero is one
    ItemInfo microcodeInfo;
    UINT32 microcodeSize = 0;
    if (intelMicrocodeFitInfo(ByteReader(data), localOffset, microcodeInfo, microcodeSize) == U_SUCCESS
        && microcodeSize > 0) {
        const UByteArray update = data.mid((int)localOffset, (int)microcodeSize);
        if (calculateChecksum32(reinterpret_cast<const UINT32*>(update.constData()), microcodeSize) == 0) {
            component.name = intelFitEntryTypeName(INTEL_FIT_TYPE_MICROCODE);
            component.namedByContents = true;
            component.size = microcodeSize;
            component.info = microcodeInfo;
            return;
        }
    }
    component.info.hex("Local offset", localOffset, 8);
}

static void followComponent(ParserContext & context, const FitTable & table, const UINT32 number,
                            const UINT32 localOffset, FitComponent & component, FitBootGuard & bootGuard)
{
    const UINT8 type = table.entries[number].Type;
    const UByteArray data = context.model->full(component.item);
    switch (type) {
        case INTEL_FIT_TYPE_MICROCODE:
            (void)intelMicrocodeFitInfo(ByteReader(data), localOffset, component.info, component.size);
            break;
        case INTEL_FIT_TYPE_STARTUP_AC_MODULE: followAcm(context, localOffset, component, bootGuard); break;
        case INTEL_FIT_TYPE_BOOT_GUARD_KEY_MANIFEST:
            followKeyManifest(context, data, localOffset, number == table.checkedKeyManifest, component,
                              bootGuard);
            break;
        case INTEL_FIT_TYPE_BOOT_GUARD_BOOT_POLICY:
            followBootPolicy(context, data, localOffset, number == table.checkedBootPolicy, component, bootGuard);
            break;
        case INTEL_FIT_TYPE_PLATFORM_BOOT_POLICY:
            followPlatformBootPolicy(context, data, localOffset, component);
            break;
        case INTEL_FIT_TYPE_FSP_BOOT_MANIFEST: followFspManifest(context, data, localOffset, component); break;
        default:
            if (INTEL_FIT_TYPE_IS_OEM(type))
                followOemEntry(context, data, localOffset, component);
            break;
    }
}

static void addIndexAndPorts(const INTEL_FIT_ENTRY & entry, ItemInfo & info)
{
    INTEL_FIT_INDEX_IO_ADDRESS policy;
    static_assert(sizeof(policy) == sizeof(UINT64), "the index and the ports take the place of the address");
    memcpy(&policy, &entry, sizeof(policy));
    info.hex("Index", policy.Index, 4);
    info.hex("Bit position", policy.BitPosition, 2);
    info.hex("Access width", policy.AccessWidthInBytes, 2);
    info.hex("Data register address", policy.DataRegisterAddress, 4);
    info.hex("Index register address", policy.IndexRegisterAddress, 4);
}

// The address of an entry is a reference, wherever it points. It belongs to the item of the entry, or to the item
// the table is in when the entries have none
static void addEntryReference(ParserContext & context, const FitTable & table, const UINT32 number)
{
    const UINT64 address = table.entries[number].Address;
    const UModelIndex item = entryItem(context.model, table, number);
    if (item.isValid()) {
        (void)context.addReference(item, 0, sizeof(address), address, ReferenceEncodings::PhysicalAddress);
        return;
    }
    const UINT32 field = table.offset + number * (UINT32)sizeof(INTEL_FIT_ENTRY);
    (void)context.addReference(table.item, field, sizeof(address), address, ReferenceEncodings::PhysicalAddress);
}

// An update can have the parts of the flash in another order, or only some of them, so an address that isn't in it
// is no fault of the table
static void reportEntryOutside(ParserContext & context, const FitTable & table, const UINT32 number)
{
    const INTEL_FIT_ENTRY & entry = table.entries[number];
    const UString text =
        usprintf("FIT entry #%u of type %02Xh points to %016" PRIX64 "h, outside of the opened image", number,
                 (UINT32)entry.Type, entry.Address);
    UINT8 level = MessageLevels::Error;
    if (context.model->findParentOfType(table.item, Types::Capsule).isValid())
        level = MessageLevels::Warning;
    const Message message = { level, FitMessages::EntryOutsideImage, text, table.item };
    context.addMessage(message);
}

// Finds the item an entry points at, which the processor expects at that address, and reads what it is
static FitComponent followEntry(ParserContext & context, const FitTable & table, const UINT32 number,
                                FitBootGuard & bootGuard)
{
    const INTEL_FIT_ENTRY & entry = table.entries[number];
    FitComponent component;
    component.name = intelFitEntryTypeName(entry.Type);
    component.namedByContents = false;
    component.size = entry.Size;
    if (entry.Type == INTEL_FIT_TYPE_BIOS_STARTUP_MODULE)
        component.size *= INTEL_FIT_STARTUP_MODULE_SIZE_UNIT;
    if (hasIndexAndPorts(entry)) {
        addIndexAndPorts(entry, component.info);
        return component;
    }
    if (isEmptyEntry(entry)) {
        component.info.yesNo("Empty", true);
        return component;
    }
    if (entry.Address == INTEL_FIT_ADDRESS_PLACEHOLDER)
        return component;

    const bool inImage = entry.Address >= context.imageState.addressDiff && entry.Address < 0x100000000ULL;
    const bool unused = entry.Type == INTEL_FIT_TYPE_EMPTY;
    if (inImage || !unused)
        addEntryReference(context, table, number);

    ReferenceTarget target;
    if (resolvePhysicalAddress(context.model, table.image, entry.Address, target)) {
        component.item = target.item;
        followComponent(context, table, number, target.offset, component, bootGuard);
    }
    else if (inImage) {
        context.msgError(FitMessages::EntryMissing, usprintf("FIT entry #%u not found in the image", number),
                         table.item);
    }
    else if (!unused) {
        reportEntryOutside(context, table, number);
    }
    return component;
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

// An entry of a platform manufacturer at the address and size of a range the checked Boot Policy's PMDA lists is
// named after the range's tag
static void namePmdaRegions(ParserContext & context, const FitTable & table,
                            const std::vector<IntelPmdaRange> & ranges, std::vector<FitComponent> & components)
{
    for (size_t i = 1; i < components.size(); i++) {
        const INTEL_FIT_ENTRY & entry = table.entries[i];
        FitComponent & component = components[i];
        size_t number = 0;
        while (number < ranges.size()
               && (ranges[number].address != entry.Address || ranges[number].size != entry.Size)) {
            number++;
        }
        if (!INTEL_FIT_TYPE_IS_OEM(entry.Type) || component.namedByContents || number == ranges.size())
            continue;

        component.name = UString("PMDA region ") + ranges[number].tag;
        // A _FBM region starts with a table of ranges, which only its tag tells from other data
        ReferenceTarget target;
        if (ranges[number].tag == UString("_FBM")
            && resolvePhysicalAddress(context.model, table.image, entry.Address, target)) {
            addFbmRanges(context.model->full(target.item), target.offset, entry.Size, component.info);
        }
    }
}

// The items of the entries show what they lead to
static void showComponents(TreeModel* model, const FitTable & table, const std::vector<FitComponent> & components)
{
    for (UINT32 i = 1; i < (UINT32)components.size(); i++) {
        const UModelIndex item = entryItem(model, table, i);
        if (!item.isValid())
            return;
        ItemInfo info;
        // Many entries leave out the size, or state another one than their component has
        if (components[i].size != table.entries[i].Size)
            info.size("Component size", components[i].size);
        info.add(components[i].info);
        model->setName(item, components[i].name);
        if (!info.toString().isEmpty())
            model->addInfoLine(item, info.toString());
    }
}

// The startup ACM verifies the Key Manifest, which holds the hash of the key of the Boot Policy
static void verifyBootGuardChain(ParserContext & context, const FitBootGuard & bootGuard)
{
    if (bootGuard.checkedKeyManifest.isValid() && bootGuard.checkedBootPolicy.isValid()) {
        const UString line = verifyBootPolicyKeyHash(context, bootGuard.chain, bootGuard.checkedKeyManifest,
                                                     bootGuard.checkedBootPolicy);
        context.securityInfo += UString("Intel Boot Guard chain of trust\n") + line + UString("\n");
    }
    if (!bootGuard.acm.isValid())
        return;
    if (!bootGuard.keyManifest.isValid()) {
        context.msgInfo(BootGuardMessages::AcmWithoutKeyManifest,
                        UString("Startup ACM found, but KeyManifest is not"), bootGuard.acm);
    }
    else if (!bootGuard.bootPolicy.isValid()) {
        context.msgWarning(BootGuardMessages::KeyManifestWithoutBootPolicy,
                           UString("Startup ACM and Key Manifest found, Boot Policy is not"),
                           bootGuard.keyManifest);
    }
}

// Follows the FIT that the processor reads
static void followFit(ParserContext & context, FitTable & table)
{
    // The CPU reads the FIT before it runs any code, and runs the startup ACM it names before the BIOS
    context.addRecoveryPath(table.item, RecoveryPathReasons::Fit);
    // The parser followed the pointer to the FIT, and with this reference the builder leaves the FIT in its place
    const ImageState & state = context.imageState;
    if (state.fitPointerSource.isValid()) {
        (void)context.addReference(state.fitPointerSource, state.fitPointerField, sizeof(state.fitPointer),
                                   state.fitPointer, ReferenceEncodings::PhysicalAddress,
                                   ReferencePurposes::FitPointer);
    }
    if (!readFit(context, table))
        return;
    table.checkedKeyManifest = findCheckedManifest(context, table, INTEL_FIT_TYPE_BOOT_GUARD_KEY_MANIFEST,
                                                   FitMessages::SeveralKeyManifests, "Key Manifests");
    table.checkedBootPolicy = findCheckedManifest(context, table, INTEL_FIT_TYPE_BOOT_GUARD_BOOT_POLICY,
                                                  FitMessages::SeveralBootPolicies, "Boot Policies");

    // What each entry leads to. The first one stands for the header, so that the numbers are those of the entries
    FitBootGuard bootGuard;
    std::vector<FitComponent> components(1);
    for (UINT32 i = 1; i < (UINT32)table.entries.size(); i++) {
        if (table.entries[i].Type == INTEL_FIT_TYPE_HEADER) {
            context.msgError(FitMessages::SecondHeader, UString("Second FIT header found, the table is damaged"),
                             table.item);
            return;
        }
        components.push_back(followEntry(context, table, i, bootGuard));
    }

    // These compare an entry with others that can come after it, so they wait for all of them
    for (size_t i = 1; i < components.size(); i++) {
        verifyPlatformBootPolicyKeyHash(context, components[i].keyHash, bootGuard.chain, components[i].item,
                                        components[i].info);
    }
    namePmdaRegions(context, table, bootGuard.pmdaRanges, components);
    showComponents(context.model, table, components);
    verifyBootGuardChain(context, bootGuard);
}

static REFERENCE_RECORD addressReference(const UINT64 value, const UINT32 field, const UINT8 width,
                                         const UINT32 swapSize)
{
    REFERENCE_RECORD reference = { };
    reference.value = value;
    reference.field = field;
    reference.width = width;
    reference.swapSize = swapSize;
    reference.encoding = ReferenceEncodings::PhysicalAddress;
    if (swapSize != 0)
        reference.encoding = ReferenceEncodings::SwappedPhysicalAddress;
    return reference;
}

// The address in an entry of a FIT, if it is for microcode and isn't a placeholder
static bool readMicrocodeAddress(const TreeModel* model, const UModelIndex & item, UINT64 & address)
{
    INTEL_FIT_ENTRY entry;
    const UByteArray bytes = model->header(item);
    if (!ByteReader(bytes).read(0, entry)
        || entry.Type != INTEL_FIT_TYPE_MICROCODE
        || entry.Address == INTEL_FIT_ADDRESS_PLACEHOLDER)
        return false;
    address = entry.Address;
    return true;
}

// The manifest that the first entry of this type leads to. A FIT lists one of each kind
static bool findSecondManifest(const TreeModel* model, const UModelIndex & fit, const SecondFitPointer & pointer,
                               const UINT8 type, ReferenceTarget & target)
{
    for (int i = 0; i < model->rowCount(fit); i++) {
        const UModelIndex item = model->index(i, 0, fit);
        INTEL_FIT_ENTRY entry;
        const UByteArray bytes = model->header(item);
        if (!ByteReader(bytes).read(0, entry) || entry.Type != type)
            continue;
        const REFERENCE_RECORD reference = addressReference(entry.Address, offsetof(INTEL_FIT_ENTRY, Address),
                                                            sizeof(entry.Address), pointer.swapSize);
        return resolveReference(model, item, reference, target);
    }
    return false;
}

// After a top swap the ACM verifies the manifests of the second boot block as it does those of the first one
static void followSecondManifests(ParserContext & context, const UModelIndex & fit,
                                  const SecondFitPointer & pointer)
{
    BootGuardChain chain;
    ReferenceTarget keyManifest;
    ReferenceTarget bootPolicy;
    const bool hasKeyManifest =
        findSecondManifest(context.model, fit, pointer, INTEL_FIT_TYPE_BOOT_GUARD_KEY_MANIFEST, keyManifest)
        && verifySecondKeyManifest(context, keyManifest.item, keyManifest.offset, chain);
    const bool hasBootPolicy =
        findSecondManifest(context.model, fit, pointer, INTEL_FIT_TYPE_BOOT_GUARD_BOOT_POLICY, bootPolicy)
        && verifySecondBootPolicy(context, bootPolicy.item, bootPolicy.offset, pointer.blockSize, chain);
    if (hasKeyManifest && hasBootPolicy)
        (void)verifyBootPolicyKeyHash(context, chain, keyManifest.item, bootPolicy.item);
}

// The FIT of a second boot block is the one that the processor reads after a top swap, with addresses for then
static void followSecondFit(ParserContext & context, const UModelIndex & image, const UModelIndex & fit,
                            const SecondFitPointer & pointer)
{
    const TreeModel* model = context.model;
    ReferenceTarget target;
    context.addRecoveryPath(fit, RecoveryPathReasons::Fit);
    if (resolvePhysicalAddress(model, image, pointer.address, target)
        && (UINT64)target.offset + sizeof(pointer.value) <= model->fullSize(target.item)) {
        REFERENCE_RECORD reference =
            addressReference(pointer.value, target.offset, sizeof(pointer.value), pointer.swapSize);
        reference.purpose = ReferencePurposes::FitPointer;
        (void)context.addReference(target.item, reference);
    }
    for (int i = 0; i < model->rowCount(fit); i++) {
        const UModelIndex item = model->index(i, 0, fit);
        UINT64 address = 0;
        if (!readMicrocodeAddress(model, item, address))
            continue;
        const REFERENCE_RECORD reference =
            addressReference(address, offsetof(INTEL_FIT_ENTRY, Address), sizeof(address), pointer.swapSize);
        if (resolveReference(model, item, reference, target))
            (void)context.addReference(item, reference);
    }
    followSecondManifests(context, fit, pointer);
}

static bool leadsToUpdate(const TreeModel* model, const UModelIndex & item, const REFERENCE_RECORD & reference)
{
    ReferenceTarget target;
    return resolveReference(model, item, reference, target)
        && model->type(target.item) == Types::IntelMicrocode
        && target.offset == 0;
}

// Of a FIT that nothing points to, nobody knows who reads it. Many lie in a copy of the whole BIOS, whose
// addresses are for the place of the original. There, an entry leads to the update of the copy, which lies as far
// from the FIT as in the original, or to an empty place there. Other entries only count where they lead to an
// update, and don't tell how firmware finds that
static void followCopiedFit(ParserContext & context, const UModelIndex & fit,
                            const std::vector<UINT32> & originals)
{
    const TreeModel* model = context.model;
    std::set<UINT32> distances;
    std::vector<UModelIndex> withoutUpdate;
    for (int i = 0; i < model->rowCount(fit); i++) {
        const UModelIndex item = model->index(i, 0, fit);
        UINT64 address = 0;
        if (!readMicrocodeAddress(model, item, address))
            continue;
        REFERENCE_RECORD reference =
            addressReference(address, offsetof(INTEL_FIT_ENTRY, Address), sizeof(address), 0);
        bool isInCopy = false;
        for (size_t k = 0; k < originals.size() && !isInCopy; k++) {
            reference.copyDistance = originals[k] - model->base(fit);
            isInCopy = leadsToUpdate(model, item, reference);
        }
        if (isInCopy) {
            (void)context.addReference(item, reference);
            distances.insert(reference.copyDistance);
            continue;
        }
        reference.copyDistance = 0;
        if (leadsToUpdate(model, item, reference))
            (void)context.addRecord(item, reference);
        else
            withoutUpdate.push_back(item);
    }
    for (size_t i = 0; i < withoutUpdate.size() && distances.size() == 1; i++) {
        UINT64 address = 0;
        (void)readMicrocodeAddress(model, withoutUpdate[i], address);
        REFERENCE_RECORD reference =
            addressReference(address, offsetof(INTEL_FIT_ENTRY, Address), sizeof(address), 0);
        reference.copyDistance = *distances.begin();
        ReferenceTarget target;
        if (resolveReference(model, withoutUpdate[i], reference, target))
            (void)context.addReference(withoutUpdate[i], reference);
    }
}

static void collectFits(const TreeModel* model, const UModelIndex & index, std::vector<UModelIndex> & fits)
{
    if (model->compressed(index))
        return;
    if (model->type(index) == Types::IntelFit)
        fits.push_back(index);
    for (int i = 0; i < model->rowCount(index); i++)
        collectFits(model, model->index(i, 0, index), fits);
}

void followIntelFit(ParserContext & context, const UModelIndex & image)
{
    FitTable table;
    table.image = image;
    table.offset = 0;
    table.checkedKeyManifest = 0;
    table.checkedBootPolicy = 0;
    findFit(context, image, table);
    if (table.item.isValid())
        followFit(context, table);

    std::vector<UModelIndex> fits;
    collectFits(context.model, image, fits);
    std::vector<UINT32> originals; // The FITs that something points to, by their places
    std::vector<UModelIndex> copies;
    std::set<UINT64> usedPointers;
    if (table.item.isValid())
        originals.push_back(context.model->base(table.item) + table.offset);
    for (size_t i = 0; i < fits.size(); i++) {
        if (fits[i] == table.item)
            continue;
        const UINT32 base = context.model->base(fits[i]);
        SecondFitPointer pointer = { };
        const bool hasPointer = findSecondPointer(context, base + (UINT32)context.imageState.addressDiff, pointer)
            && usedPointers.insert(pointer.address).second;
        if (!hasPointer) {
            copies.push_back(fits[i]);
            continue;
        }
        followSecondFit(context, image, fits[i], pointer);
        originals.push_back(base);
    }
    for (size_t i = 0; i < copies.size(); i++)
        followCopiedFit(context, copies[i], originals);
}
