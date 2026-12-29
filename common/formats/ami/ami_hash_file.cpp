/* ami_hash_file.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of AMI's files with the hashes of protected ranges, and the check of those hashes.
 */

#include "ami_hash_file.h"

#include <algorithm>
#include <cstddef>
#include <string>

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../messages.h"
#include "../../protectedranges.h"
#include "../../records.h"
#include "../../types.h"
#include "../../utility.h"
#include "../uefi/uefi_volume.h"
#include "ami_hashed_rom_layout.h"

// The hash of version 1 covers the files of the volume up to the next multiple of this
#define AMI_V1_SIZE_ALIGNMENT 0x400

// The tool that makes version 2 looks for the last file in steps of this, and takes one step more
#define AMI_HASHED_SIZE_STEP 0x200

#define AMI_SHORT_V3_BLANK_SIZE 16 // The FFh bytes at the end of the short form of version 3

extern const UByteArray AMI_HASH_FILE_GUID // CBC91F44-A4BC-4A5B-8696-703451D0B053
    ("\x44\x1F\xC9\xCB\xBC\xA4\x5B\x4A\x86\x96\x70\x34\x51\xD0\xB0\x53", 16);
extern const UByteArray AMI_VOLUME_HASH_FILE_GUID_0 // 98DB68E0-5AB6-4A48-80C8-EAC6C51180FC
    ("\xE0\x68\xDB\x98\xB6\x5A\x48\x4A\x80\xC8\xEA\xC6\xC5\x11\x80\xFC", 16);
extern const UByteArray AMI_VOLUME_HASH_FILE_GUID_1 // E869E15D-9A95-433E-88AA-ECF0962D21D2
    ("\x5D\xE1\x69\xE8\x95\x9A\x3E\x43\x88\xAA\xEC\xF0\x96\x2D\x21\xD2", 16);

bool isAmiHashFile(const UByteArray & fileGuid)
{
    return fileGuid == AMI_HASH_FILE_GUID
        || fileGuid == AMI_VOLUME_HASH_FILE_GUID_0
        || fileGuid == AMI_VOLUME_HASH_FILE_GUID_1;
}

static void addHash(ItemInfo & info, const UINT8 (&hash)[SHA256_HASH_SIZE])
{
    info.text("Hash (SHA256)", hexBytes(std::string(reinterpret_cast<const char*>(hash), sizeof(hash))));
}

// The offset of the hash is the one in the item, or 0
static void keepRange(ParserContext & context, const UModelIndex & section, const UINT8 type,
                      const UINT8 (&hash)[SHA256_HASH_SIZE], const UINT32 hashOffset, const UINT32 address,
                      const UINT32 size)
{
    if (!isUsedRange(address, size))
        return;
    PROTECTED_RANGE range = { };
    range.Offset = address;
    range.Size = size;
    range.AlgorithmId = TCG_HASH_ALGORITHM_ID_SHA256;
    range.Hash = UByteArray(reinterpret_cast<const char*>(hash), sizeof(hash));
    range.Type = type;
    range.Source = section;
    range.HashOffset = hashOffset;
    context.protectedRanges.push_back(range);
}

static void parseV1(ParserContext & context, const UByteArray & data, const UModelIndex & section)
{
    AMI_HASH_FILE_V1 file = { };
    (void)ByteReader(data).read(0, file);
    ItemInfo info;
    info.hex("Size", file.Size);
    addHash(info, file.Hash);
    context.securityInfo += UString("Protected range:\n") + info.toString();
    // Its hash is signed in all known firmware, so it can't be calculated anew
    keepRange(context, section, PROTECTED_RANGE_VENDOR_HASH_AMI_V1, file.Hash, 0, 0, file.Size);
}

static void parseV2(ParserContext & context, const UByteArray & data, const UModelIndex & section)
{
    AMI_HASH_FILE_V2 file = { };
    (void)ByteReader(data).read(0, file);
    ItemInfo info;
    for (size_t i = 0; i < AMI_HASH_FILE_V2_RANGES; i++) {
        const AMI_HASH_FILE_RANGE & range = file.Ranges[i];
        info.text("Address", usprintf("%08Xh, Size: %Xh", range.Address, range.Size));
        addHash(info, range.Hash);
        const UINT32 hashOffset = (UINT32)(context.model->headerSize(section) + i * sizeof(range));
        keepRange(context, section, PROTECTED_RANGE_VENDOR_HASH_AMI_V2, range.Hash, hashOffset, range.Address,
                  range.Size);
    }
    context.securityInfo += UString("Protected ranges:\n") + info.toString();
}

static void parseV3(ParserContext & context, const UByteArray & data, const UModelIndex & section)
{
    // The short form reads as the long one with the reserved bytes it lacks
    AMI_HASH_FILE_V3 file = { };
    const UByteArray whole = data + UByteArray((int)(sizeof(file) - data.size()), (char)ERASED_BYTE);
    (void)ByteReader(whole).read(0, file);
    static const char* const labels[AMI_HASH_FILE_V3_SEGMENTS] = {
        "FV base segment 0 address",
        "FV base segment 1 address",
        "FV base segment 2 address",
    };
    const UINT32 hashOffset = context.model->headerSize(section);
    ItemInfo info;
    for (size_t i = 0; i < AMI_HASH_FILE_V3_SEGMENTS; i++) {
        const UINT32 address = file.SegmentAddresses[i];
        const UINT32 size = file.SegmentSizes[i];
        info.text(labels[i], usprintf("%08Xh, Size: %Xh", address, size));
        keepRange(context, section, PROTECTED_RANGE_VENDOR_HASH_AMI_V3, file.Hash, hashOffset, address, size);
    }
    info.text("Nested FV base address",
              usprintf("%08Xh, Size: %Xh", file.NestedVolumeAddress, file.NestedVolumeSize));
    keepRange(context, section, PROTECTED_RANGE_VENDOR_HASH_AMI_V3, file.Hash, hashOffset,
              file.NestedVolumeAddress, file.NestedVolumeSize);
    addHash(info, file.Hash);
    context.securityInfo += UString("Protected ranges:\n") + info.toString();
}

// A file of 80 bytes has version 2, or the short form of version 3. The four bytes behind the first address are
// the second address in version 3, which is 0 or above the first, and the size of the first range in version 2
static bool isShortV3(const UByteArray & data)
{
    UINT32 addresses[2] = { };
    if (data.size() != sizeof(AMI_HASH_FILE_V2)
        || !ByteReader(data).read(offsetof(AMI_HASH_FILE_V3, SegmentAddresses), addresses))
        return false;
    if (addresses[1] != 0 && addresses[1] <= addresses[0])
        return false;
    return isUniformByte(data.right(AMI_SHORT_V3_BLANK_SIZE), ERASED_BYTE) != 0;
}

USTATUS parseAmiHashFile(ParserContext & context, const UByteArray & fileGuid, const UModelIndex & section)
{
    if (!section.isValid())
        return U_INVALID_PARAMETER;
    TreeModel* model = context.model;
    const UByteArray data = model->body(section);
    const size_t size = data.size();
    const UModelIndex file = model->parent(section);
    const UString place = usprintf(" found at base %08Xh", model->base(file));
    // A file of FFh bytes was left for a tool that fills it in, and protects nothing
    if (size > 0 && isUniformByte(data, ERASED_BYTE)) {
        context.securityInfo += UString("AMI protected ranges hash file") + place + UString(" is not filled in\n");
        model->setText(file, UString("AMI protected ranges hash file, not filled in"));
        return U_SUCCESS;
    }

    const bool isMain = fileGuid == AMI_HASH_FILE_GUID;
    const bool hasShortV3 = isMain && isShortV3(data);
    if (isMain && size == sizeof(AMI_HASH_FILE_V1)) {
        context.securityInfo += UString("AMI protected ranges hash file v1") + place + UString("\n");
        parseV1(context, data, section);
        model->setText(file, UString("AMI v1 protected ranges hash file"));
    }
    else if (hasShortV3 || (isMain && size == sizeof(AMI_HASH_FILE_V3))) {
        context.securityInfo += UString("AMI v3 protected ranges hash file") + place + UString("\n");
        parseV3(context, data, section);
        model->setText(file, UString("AMI v3 protected ranges hash file"));
    }
    else if (size == sizeof(AMI_HASH_FILE_V2)) {
        context.securityInfo += UString("AMI v2 protected ranges hash file") + place + UString("\n");
        parseV2(context, data, section);
        model->setText(file, UString("AMI v2 protected ranges hash file"));
    }
    else {
        context.msgError(AmiMessages::HashFileUnknown,
                         UString("Unknown or corrupted AMI protected ranges hash file"), file);
    }
    return U_SUCCESS;
}

// Where the free space at the end of a volume starts, or the size of the volume if it has none
static UINT32 endOfFiles(const TreeModel* model, const UModelIndex & volume)
{
    const UModelIndex last = model->index(model->rowCount(volume) - 1, 0, volume);
    const bool hasFreeSpace = last.isValid() && model->type(last) == Types::FreeSpace;
    return hasFreeSpace ? model->offset(last) : model->fullSize(volume);
}

static void verifyV1(ParserContext & context, const UModelIndex & root, PROTECTED_RANGE range)
{
    const TreeModel* model = context.model;
    const UModelIndex & dxeCore = context.imageState.dxeCore;
    if (!dxeCore.isValid()) {
        context.msgWarning(
            ProtectedRangeMessages::AmiV1WithoutDxeCore,
            UString("Can't determine DXE volume offset, AMI v1 protected range hash can't be verified"), root);
        keepUnplacedHash(context, range, IntegrityMechanisms::AmiV1);
        return;
    }
    const UModelIndex volume = model->findLastParentOfType(dxeCore, Types::Volume);
    if (!volume.isValid()) {
        context.msgWarning(
            ProtectedRangeMessages::AmiV1WithoutDxeVolume,
            UString("Can't determine DXE volume offset, AMI v1 protected range hash can't be verified"), root);
        keepUnplacedHash(context, range, IntegrityMechanisms::AmiV1);
        return;
    }
    range.Offset = model->base(volume);
    if (!isRangeInImage(context, root, range, "AMI v1")) {
        keepPartInImage(context, range, IntegrityMechanisms::AmiV1);
        return;
    }
    const UINT8 result = verifyRange(context, range);
    if (result == IntegrityResults::Invalid) {
        // A volume whose files end elsewhere than the range was changed after the hash was made
        const UINT32 end = endOfFiles(model, volume);
        const UINT64 blocks = ((UINT64)end + AMI_V1_SIZE_ALIGNMENT - 1) / AMI_V1_SIZE_ALIGNMENT;
        UString text = rangeMismatchText("AMI v1", range);
        if (blocks * AMI_V1_SIZE_ALIGNMENT != range.Size)
            text += usprintf(", the files of the volume end at %Xh", end);
        context.msgError(ProtectedRangeMessages::AmiV1HashInvalid, text, model->findByBase(range.Offset));
    }
    keepRangeResult(context, range, IntegrityMechanisms::AmiV1, result);
}

// Firmware keeps a backup of its boot block at another address. Its range has the size of the boot block's, in the
// same hash file or in the one of the second boot block. Whether the boot block that this range would be the
// backup of is valid
static bool isBackupOfValidBlock(ParserContext & context, const PROTECTED_RANGE & range)
{
    // The boot block is the first range of this size in the same file, or else the topmost one of the other files.
    // So one more hash decides it, however many ranges there are
    PROTECTED_RANGE block = range;
    bool isInFile = false;
    for (size_t i = 0; i < context.protectedRanges.size(); i++) {
        const PROTECTED_RANGE & other = context.protectedRanges[i];
        if (other.Type != range.Type || other.Size != range.Size || isInFile)
            continue;
        isInFile = other.Source == range.Source && other.HashOffset < range.HashOffset;
        if (isInFile || (other.Source != range.Source && other.Offset > block.Offset))
            block = other;
    }
    if (block.Offset == range.Offset)
        return false;
    placeRangeInCopy(context, block);
    const bool isInImage = (UINT64)block.Offset + block.Size <= (UINT64)context.openedImage.size();
    return isInImage && verifyRange(context, block) == IntegrityResults::Valid;
}

static void verifyV2(ParserContext & context, const UModelIndex & root, const PROTECTED_RANGE & addressedRange)
{
    PROTECTED_RANGE range = addressedRange;
    placeRangeInCopy(context, range);
    if (!isRangeInImage(context, root, range, "AMI v2")) {
        keepPartInImage(context, range, IntegrityMechanisms::AmiV2);
        return;
    }
    const UINT8 result = verifyRange(context, range);
    if (result == IntegrityResults::Invalid && isBackupOfValidBlock(context, addressedRange)) {
        // The backup starts with a volume. Without one the range holds other data, which no hash protects
        UINT32 signature = 0;
        const bool isPresent =
            ByteReader(context.openedImage).read((UINT64)range.Offset + EFI_FV_SIGNATURE_OFFSET, signature)
            && signature == EFI_FV_SIGNATURE;
        const char* const state = isPresent ? "hash invalid" : "not in the image";
        context.model->addInfoLine(range.Source,
                                   usprintf("Boot block backup at %08Xh: %s", addressedRange.Offset, state));
        if (isPresent)
            keepRangeResult(context, range, IntegrityMechanisms::AmiV2, result);
        return;
    }
    // The signed layout went into the range after this hash was made, and what the layout was before isn't known
    UINT8 onlyLayoutDiffers = IntegrityResults::Invalid;
    if (result == IntegrityResults::Invalid)
        onlyLayoutDiffers = onlyHashedRomLayoutDiffers(context, range.Offset, range.Size);
    if (onlyLayoutDiffers != IntegrityResults::Invalid) {
        const char* reason = "there is too much to hash";
        if (onlyLayoutDiffers == IntegrityResults::Valid)
            reason = "only the hashed ROM layout in it differs";
        ItemInfo info;
        info.hex("Range address", addressedRange.Offset);
        info.notVerified("Range hash", reason);
        context.model->addInfoLine(range.Source, info.toString());
        keepPartInImage(context, range, IntegrityMechanisms::AmiV2);
        return;
    }
    if (result == IntegrityResults::Invalid)
        context.msgError(ProtectedRangeMessages::AmiV2HashInvalid, rangeMismatchText("AMI v2", range),
                         context.model->findByBase(range.Offset));
    keepRangeResult(context, range, IntegrityMechanisms::AmiV2, result);
}

// The hash file of version 3 in the topmost place of the image, which is the one of the boot block: its ranges
static std::vector<PROTECTED_RANGE> bootBlockRangesV3(const ParserContext & context)
{
    const TreeModel* model = context.model;
    std::vector<PROTECTED_RANGE> found;
    for (size_t i = 0; i < context.protectedRanges.size(); i++) {
        const PROTECTED_RANGE & range = context.protectedRanges[i];
        if (range.Type != PROTECTED_RANGE_VENDOR_HASH_AMI_V3 || !model->inImage(range.Source))
            continue;
        if (!found.empty() && model->base(range.Source) > model->base(found[0].Source))
            found.clear();
        if (found.empty() || range.Source == found[0].Source)
            found.push_back(range);
    }
    return found;
}

// Firmware keeps a backup of its boot block, with a hash file of its own that can be older than the rest. Whether
// the file of the boot block has a valid hash over all these ranges, and maybe over more behind them
static bool isInBackupOfValidBlock(ParserContext & context, const std::vector<PROTECTED_RANGE> & ranges)
{
    std::vector<PROTECTED_RANGE> block = bootBlockRangesV3(context);
    if (block.size() < ranges.size() || block[0].Source == ranges[0].Source)
        return false;
    for (size_t i = 0; i < block.size(); i++) {
        placeRangeInCopy(context, block[i]);
        if ((UINT64)block[i].Offset + block[i].Size > (UINT64)context.openedImage.size())
            return false;
        if (i < ranges.size() && (block[i].Offset != ranges[i].Offset || block[i].Size != ranges[i].Size))
            return false;
    }
    UByteArray data;
    return joinRanges(context, block, 1, data) && hashOf(TCG_HASH_ALGORITHM_ID_SHA256, data) == block[0].Hash;
}

static UModelIndex outermostVolumeAt(const TreeModel* model, const UINT32 base)
{
    const UModelIndex item = model->findByBase(base);
    const UModelIndex volume = model->findLastParentOfType(item, Types::Volume);
    if (!volume.isValid() && item.isValid() && model->type(item) == Types::Volume)
        return item;
    return volume;
}

// Some files state a range that is longer than its volume and ends amid the files of another one. What was hashed
// in place of that isn't known
static bool endsInOtherVolume(const TreeModel* model, const std::vector<PROTECTED_RANGE> & ranges)
{
    for (size_t i = 0; i < ranges.size(); i++) {
        const UINT32 end = ranges[i].Offset + ranges[i].Size;
        const UModelIndex first = outermostVolumeAt(model, ranges[i].Offset);
        const UModelIndex last = outermostVolumeAt(model, end);
        if (first.isValid() && last.isValid() && first != last && end != model->base(last))
            return true;
    }
    return false;
}

// What to say about a wrong hash. One that nobody can judge isn't verified
static UINT8 explainWrongHashV3(ParserContext & context, const std::vector<PROTECTED_RANGE> & ranges)
{
    const UModelIndex & source = ranges[0].Source;
    const char* label = "Range hash";
    ItemInfo info;
    if (isInBackupOfValidBlock(context, ranges)) {
        info.text(label, UString("invalid, the one in the boot block is valid"));
        context.model->addInfoLine(source, info.lines());
        return IntegrityResults::Invalid;
    }
    if (endsInOtherVolume(context.model, ranges)) {
        info.notVerified(label, "a range ends inside another volume");
        context.model->addInfoLine(source, info.lines());
        return IntegrityResults::NotVerified;
    }
    context.msgError(ProtectedRangeMessages::AmiV3HashInvalid,
                     UString("AMI v3 protected ranges hash mismatch, opened image may refuse to boot"), source);
    return IntegrityResults::Invalid;
}

// The ranges are one check, which can't be done when one of them lies outside the image
static void verifyV3(ParserContext & context, const UModelIndex & root, std::vector<PROTECTED_RANGE> ranges)
{
    std::vector<PROTECTED_RANGE> inImage;
    for (size_t i = 0; i < ranges.size(); i++) {
        PROTECTED_RANGE & range = ranges[i];
        placeRangeInCopy(context, range);
        if (!isRangeInImage(context, root, range, "AMI v3"))
            continue;
        inImage.push_back(range);
    }
    UINT8 result = IntegrityResults::NotVerified;
    UByteArray data;
    if (inImage.size() == ranges.size() && joinRanges(context, inImage, 1, data)) {
        const bool isValid = hashOf(TCG_HASH_ALGORITHM_ID_SHA256, data) == ranges[0].Hash;
        result = integrityResultOf(isValid);
    }
    if (result == IntegrityResults::Invalid)
        result = explainWrongHashV3(context, ranges);

    context.integrityGroups++;
    for (size_t i = 0; i < inImage.size(); i++)
        context.addIntegrity(inImage[i].Source, IntegrityMechanisms::AmiV3, TCG_HASH_ALGORITHM_ID_SHA256, result,
                             context.integrityGroups, inImage[i].Offset, inImage[i].Size);
    if (result != IntegrityResults::NotVerified)
        context.addStoredHash(ranges[0].Source, context.integrityGroups, TCG_HASH_ALGORITHM_ID_SHA256,
                              ranges[0].HashOffset);
}

void verifyAmiHashFile(ParserContext & context, const UModelIndex & root,
                       const std::vector<PROTECTED_RANGE> & ranges)
{
    if (ranges[0].Type == PROTECTED_RANGE_VENDOR_HASH_AMI_V3) {
        verifyV3(context, root, ranges);
        return;
    }
    for (size_t i = 0; i < ranges.size(); i++) {
        if (ranges[i].Type == PROTECTED_RANGE_VENDOR_HASH_AMI_V1)
            verifyV1(context, root, ranges[i]);
        else
            verifyV2(context, root, ranges[i]);
    }
}

UINT64 endOfAmiHashedVolume(const UByteArray & image, const UINT32 offset)
{
    const ByteReader reader(image);
    EFI_FIRMWARE_VOLUME_HEADER header;
    if (!reader.read(offset, header) || !reader.fits(offset, header.FvLength))
        return 0;
    const UINT64 end = endOfVolumeFiles(image.mid((int)offset, (int)header.FvLength));
    if (end == 0)
        return 0;
    const UINT64 step = AMI_HASHED_SIZE_STEP;
    const UINT64 hashedSize = (end + step - 1) / step * step + step;
    return offset + std::min(hashedSize, (UINT64)header.FvLength);
}
