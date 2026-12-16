/* ffsparser.cpp

 Copyright (c) 2018, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHWARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.
 */

#include "ffsparser.h"
#include "messagenumbers.h"
#include "rawarea.h"
#include "resolver.h"
#include "bytereader.h"

#include <map>
#include <set>
#include <algorithm>
#include <iostream>
#include <iterator>

#include "compression/tiano.h"
#include "formats/amd/amd_psp_directory.h"
#include "ffs.h"
#include "formats/uefi/uefi_acpi.h"
#include "formats/uefi/uefi_capsule.h"
#include "formats/uefi/uefi_file.h"
#include "formats/uefi/uefi_section.h"
#include "formats/uefi/uefi_volume.h"
#include "formats/uefi/uefi_depex.h"
#include "formats/uefi/uefi_pe.h"
#include "formats/controllers/ene_firmware.h"
#include "formats/formats.h"
#include "formats/controllers/microchip_manifest.h"
#include "formats/ami/ami_capsule_header.h"
#include "formats/ami/ami_hash_file.h"
#include "formats/ami/ami_rom_layout.h"
#include "formats/dell/dell_hash_table.h"
#include "formats/dell/dell_sist_block.h"
#include "formats/hp/hp_boot_block.h"
#include "formats/hp/hp_copy_table.h"
#include "formats/hp/hp_range_table.h"
#include "formats/hp/hp_rom_layout.h"
#include "formats/hp/hp_signature_page.h"
#include "formats/hp/hp_version_block.h"
#include "formats/insyde/insyde_stored_file.h"
#include "formats/intel/intel_bios_info.h"
#include "formats/intel/intel_bpdt.h"
#include "formats/intel/intel_cpd.h"
#include "formats/intel/intel_cse_extension.h"
#include "formats/intel/intel_fpt.h"
#include "formats/intel/intel_ifwi.h"
#include "formats/intel/intel_image.h"
#include "formats/intel/intel_fit.h"
#include "formats/intel/intel_fsp.h"
#include "formats/intel/intel_key_signature.h"
#include "formats/intel/intel_me_code.h"
#include "formats/intel/intel_me_manifest.h"
#include "formats/intel/intel_microcode.h"
#include "formats/intel/intel_pfr.h"
#include "formats/intel/intel_string_packs.h"
#include "formats/microsoft/microsoft_slic.h"
#include "formats/misc/pictures.h"
#include "formats/misc/smbios_table.h"
#include "formats/msi/msi_data.h"
#include "formats/phoenix/phoenix_cmos_map.h"
#include "formats/phoenix/phoenix_evsa.h"
#include "formats/phoenix/phoenix_hash_file.h"
#include "formats/phoenix/phoenix_volume.h"
#include "formats/uefi/uefi_default_settings.h"
#include "formats/uefi/uefi_nsdb.h"
#include "formats/uefi/uefi_package_offsets.h"
#include "formats/uefi/uefi_pcd_database.h"
#include "formats/uefi/uefi_option_rom.h"
#include "formats/uefi/uefi_build_path.h"
#include "formats/uefi/uefi_trusted_key_hash.h"
#include "formats/uefi/uefi_fmp_capsule.h"
#include "formats/uefi/uefi_startup_ap.h"
#include "formats/uefi/uefi_volume_entry.h"
#include "formats/uefi/uefi_vss.h"
#include "guiddatabase.h"
#include "iteminfo.h"
#include "nvram.h"
#include "peimage.h"
#include "records.h"
#include "types.h"
#include "utility.h"
#include "keydatabase.h"

#include "nvramparser.h"

#include "crypto/rsa.h"
#include "crypto/sha1.h"
#include "crypto/sha2.h"
#include "crypto/sm3.h"

#include "parserinvariants.h"
#include "protectedranges.h"

// Constructor
FfsParser::FfsParser(TreeModel* treeModel)
    : ParserContext(treeModel),
      bruteForceFound(0),
      progressCallback(NULL),
      progressContext(NULL),
      progressPhase(ParsePhaseFirstPass),
      progressDone(0),
      bruteForceSearched(0),
      bruteForceQueued(0),
      bruteForceStopped(false)
{
    firstPassProgress = firstPassProgressHook;
    firstPassProgressOwner = this;
}

// Obtain security info
UString FfsParser::getSecurityInfo() const
{
    return securityInfo;
}

std::vector<std::pair<UString, UByteArray>> FfsParser::getPublicKeys() const
{
    return bootGuardKeys;
}

// Firmware image parsing functions
USTATUS FfsParser::parse(const UByteArray & buffer)
{
    UModelIndex root;

    // Reset global parser state
    reset(buffer);
    bruteForceFound = 0;
    bruteForceFinds.clear();
    bruteForceWork.clear();
    bruteForceGaps.clear();
    bruteForceImages.clear();
    bruteForceImageBodiesTried = 0;
    progressPhase = ParsePhaseFirstPass;
    progressDone = 0;
    bruteForceSearched = 0;
    bruteForceQueued = 0;
    bruteForceStopped = false;

    // Parse input buffer
    USTATUS result = performFirstPass(buffer, root);
    if (result == U_SUCCESS) {
        // These checks need no addresses, and leave the ranges checked below their own marking
        verifyDellHashTables(*this, root);
        verifyDellSistBlocks(*this);
        verifyHpSignaturePages(*this, root);
        verifyHpBootBlocks(*this, root);
        verifyHpCopies(*this);
        verifyInsydeStoredFiles(*this);
        verifyPfrBlocks(*this, root);
        verifySlicMarkers(*this);
        if (imageState.lastVtf.isValid() || imageState.cutFlashEnd != 0) {
            progressPhase = ParsePhaseSecondPass;
            (void)reportProgress(ParsePhaseSecondPass, 0, 1);
            result = performSecondPass(root);
            (void)reportProgress(ParsePhaseSecondPass, 1, 1);
        }
        // Only x86 firmware starts from a Volume Top File, and an image without a SEC core isn't a whole
        // firmware image, so a missing VTF is a problem only next to x86 code in a SEC core
        else if (imageState.x86SecCoreFound) {
            msgError(ImageMessages::VolumeTopFileMissing,
                     UString("Not a single Volume Top File is found, the image may be corrupted"));
        }
        if (!imageState.lastVtf.isValid() && imageState.cutFlashEnd == 0)
            checkUnmappedProtectedRanges(*this, root);
        verifyIntelFspManifests(*this);
    }

    // The brute-force search goes before the info, so its finds get their offsets and addresses too. Data the
    // first pass failed on can still hold items, and an image with finds counts as parsed, as they are shown. It
    // searches the bodies of raw files and sections, which UEFIFind's default mode leaves whole
    if (bruteForce && nonPiParsing && root.isValid()) {
        progressPhase = ParsePhaseBruteForce;
        performBruteForcePass(root);
        if (result != U_SUCCESS && !bruteForceFinds.empty()) {
            msgError(ImageMessages::ParsingFailed,
                     UString("Image parsing failed with error ")
                         + errorCodeToUString(result)
                         + UString(", the brute-force search found items in it"));
            result = U_SUCCESS;
        }
    }

    verifyEneFirmware(*this);
    listPcdTokens(*this);
    nameBuiltModules(*this);

    addDeferredReferences();

    if (root.isValid())
        findVolumeCopies(root);

    // The tree is whole here, brute-force finds included, so an item's place among its parents is final
    if (root.isValid())
        addPlacementRecords(root);

    addInfoRecursive(root);

    // Make sure all parsers upheld the invariants from parserinvariants.h, tell the user if they didn't
    progressPhase = ParsePhaseTreeCheck;
    (void)reportProgress(ParsePhaseTreeCheck, 0, 1);
    if (root.isValid())
        verifyParserInvariants(buffer);
    (void)reportProgress(ParsePhaseTreeCheck, 1, 1);
    return result;
}

// A callback that returns false in the brute-force phase stops the search, which then returns at the next point
// where the tree is whole. The other phases always finish
bool FfsParser::reportProgress(const UINT8 phase, const UINT64 done, const UINT64 total)
{
    if (progressCallback == NULL)
        return true;
    if (!progressCallback(progressContext, phase, done < total ? done : total, total)
        && phase == ParsePhaseBruteForce)
        bruteForceStopped = true;
    return !bruteForceStopped;
}

// The first pass has gone as far into the image as the end of the furthest item not in compressed data. The
// parsers that run on a find in the brute-force phase are the first pass's, but report nothing then
void FfsParser::firstPassReached(const UModelIndex & index)
{
    if (progressCallback == NULL
        || progressPhase != ParsePhaseFirstPass
        || !index.isValid()
        || model->compressed(index))
        return;
    const std::pair<UINT32, UINT32> range = model->imageRanges(index).front();
    const UINT64 end = (UINT64)range.first + range.second;
    if (end > progressDone)
        progressDone = end;
    (void)reportProgress(ParsePhaseFirstPass, progressDone, (UINT64)openedImage.size());
}

// The context calls the parser through this hook, as it doesn't know the class
void FfsParser::firstPassProgressHook(void* parser, const UModelIndex & index)
{
    static_cast<FfsParser*>(parser)->firstPassReached(index);
}

void FfsParser::verifyParserInvariants(const UByteArray & buffer)
{
    ParserInvariants invariants(model);
    const std::vector<InvariantViolation> violations = invariants.verify(buffer);
    if (violations.empty())
        return;

    // Show the first few violations next to their items, the rest is usually more of the same
    const size_t maxShown = 16;
    for (size_t i = 0; i < violations.size() && i < maxShown; i++) {
        msgError(ImageMessages::InvariantViolated,
                 UString("Parser invariant violated (") + violations[i].rule + UString("): ") + violations[i].text,
                 violations[i].index);
    }
    msgError(ImageMessages::InvariantReport,
             usprintf("%u parser invariant violation(s) found. This is a bug in UEFITool, please report it "
                      "together with this image at https://github.com/LongSoft/UEFITool/issues",
                      (unsigned)violations.size()),
             model->index(0, 0));
}

USTATUS FfsParser::performFirstPass(const UByteArray & buffer, UModelIndex & index)
{
    // Sanity check
    if (buffer.isEmpty()) {
        return U_INVALID_PARAMETER;
    }

    // Try parsing as UEFI Capsule, once the capsule is in the tree its image can't be parsed as another root
    USTATUS result = parseCapsule(*this, buffer, 0, UModelIndex(), index);
    if (result == U_SUCCESS || index.isValid()) {
        return result;
    }
    // Try parsing as some image
    return parseImage(*this, buffer, 0, UModelIndex(), index);
}

// The IBB loader partitions below an item, each with its last VTF
static void findIbbLoaders(const TreeModel* model, const UModelIndex & index,
                           std::vector<std::pair<UModelIndex, UModelIndex>> & loaders)
{
    if (model->compressed(index))
        return;
    if (model->type(index) == Types::CpdPartition
        && model->subtype(index) == Subtypes::CodeCpdPartition
        && model->name(index) == UString("IBBL")) {
        const UModelIndex vtf = lastVtfBelow(model, index);
        if (vtf.isValid())
            loaders.push_back(std::make_pair(index, vtf));
        return;
    }
    for (int i = 0; i < model->rowCount(index); i++)
        findIbbLoaders(model, model->index(i, 0, index), loaders);
}

// Maps an IBB loader partition, whose last VTF ends at 4 GB, and does the checks that need addresses in it
void FfsParser::mapIbbLoader(const UModelIndex & partition, const UModelIndex & vtf)
{
    const UINT64 diff = 0x100000000ULL - model->base(vtf) - model->fullSize(vtf);
    imageState.indexesAddressDiffs.push_back(std::make_pair(partition, diff));
    ADDRESS_MAPPING_RECORD mappingRecord = { };
    mappingRecord.addressDiff = diff + model->base(partition);
    model->addRecord(partition, mappingRecord);
    addRecoveryPath(model->findParentOfType(vtf, Types::Volume), RecoveryPathReasons::ResetVectorVolume);
    parseResetVectorData(vtf);
    checkImageBases(partition, diff);
}

USTATUS FfsParser::performSecondPass(const UModelIndex & index)
{
    // Sanity check
    if (!index.isValid() || (!imageState.lastVtf.isValid() && imageState.cutFlashEnd == 0))
        return U_INVALID_PARAMETER;

    // The CSE of Apollo Lake and Gemini Lake loads the startup code from the flash itself: an IBB loader partition
    // to right below 4 GB, and the IBB partition to another address. So the loader's VTF maps only its partition,
    // and each of several boot partitions has a loader of its own
    std::vector<std::pair<UModelIndex, UModelIndex>> loaders;
    findIbbLoaders(model, index, loaders);
    if (!loaders.empty()) {
        for (size_t i = 0; i < loaders.size(); i++)
            mapIbbLoader(loaders[i].first, loaders[i].second);
        // HP's table and the ranges of other formats name the places of the whole BIOS region all the same
        for (size_t i = 0; i < deferredReferences.size(); i++) {
            if (deferredReferences[i].second.encoding == ReferenceEncodings::PhysicalAddress)
                deferredReferences[i].second.encoding = ReferenceEncodings::BiosRegionAddress;
        }
        verifyHpRangeTables(*this, index);
        verifyPfrRootKeys(*this, index);
        verifyControllerManifests(*this, index);
        return U_SUCCESS;
    }

    // In an image without the end of its BIOS region, the last VTF is most likely not the one the processor starts
    // from. The flash still ends at 4 GB, and the descriptor tells where that is. A VTF that leads to a FIT knows
    // better, as bytes can be missing anywhere in a dump
    if (imageState.cutFlashEnd != 0 && !lastVtfLeadsToFit()) {
        imageState.addressDiff = 0x100000000ULL - imageState.cutFlashEnd;
        ADDRESS_MAPPING_RECORD mappingRecord = { };
        mappingRecord.addressDiff = imageState.addressDiff;
        model->addRecord(index, mappingRecord);
        checkProtectedRanges(*this, index);
        checkImageBases(index, imageState.addressDiff);
        return U_SUCCESS;
    }

    // Check for compressed lastVtf
    if (model->compressed(imageState.lastVtf)) {
        // The PSP loads and decompresses an AMD BIOS itself, so there a VTF in compressed data is expected
        bool amdBios = false;
        for (UModelIndex parent = imageState.lastVtf.parent(); parent.isValid() && !amdBios;
             parent = parent.parent())
            amdBios = isAmdContainer(*this, parent);
        if (!amdBios)
            msgInfo(AddressMessages::LastVtfCompressed, UString("The last VTF appears inside compressed item"),
                    imageState.lastVtf);
        checkUnmappedProtectedRanges(*this, index);
        return U_SUCCESS;
    }

    // Calculate address difference
    const UINT32 vtfSize = model->fullSize(imageState.lastVtf);
    imageState.addressDiff = 0x100000000ULL - model->base(imageState.lastVtf) - vtfSize;

    // The PSP copies the BIOS binary it starts an AMD processor in to RAM, so the VTF in there says nothing about
    // the flash. Each bank of the image ends at 4 GB, and the first pass mapped it like that
    if (model->findParentOfType(imageState.lastVtf, Types::PspFile).isValid()) {
        for (size_t i = 0; i < imageState.indexesAddressDiffs.size(); i++) {
            const UINT64 bankBase = model->base(imageState.indexesAddressDiffs[i].first);
            if (model->base(imageState.lastVtf) >= bankBase
                && model->base(imageState.lastVtf)
                    < bankBase + model->fullSize(imageState.indexesAddressDiffs[i].first))
                imageState.addressDiff = imageState.indexesAddressDiffs[i].second;
        }
    }

    // The FIT pointer sits right below 4 GB, at the end of the last VTF in most images. Some images keep reset
    // code of their own after the last volume, and there the end of the image is the top of the address space
    const UByteArray vtfBody = model->body(imageState.lastVtf);
    if (vtfBody.size() >= INTEL_FIT_POINTER_OFFSET
        && ByteReader(vtfBody).read(vtfBody.size() - INTEL_FIT_POINTER_OFFSET, imageState.fitPointer)) {
        imageState.fitPointerSource = imageState.lastVtf;
        imageState.fitPointerField =
            model->headerSize(imageState.lastVtf) + (UINT32)vtfBody.size() - INTEL_FIT_POINTER_OFFSET;
    }
    UINT32 imageEndPointer = 0;
    if (!fitSignatureAt(imageState.fitPointer, imageState.addressDiff)
        && openedImage.size() >= INTEL_FIT_POINTER_OFFSET
        && ByteReader(openedImage).read(openedImage.size() - INTEL_FIT_POINTER_OFFSET, imageEndPointer)) {
        const UINT64 imageEndDiff = 0x100000000ULL - (UINT64)openedImage.size();
        if (imageEndDiff != imageState.addressDiff && fitSignatureAt(imageEndPointer, imageEndDiff)) {
            msgWarning(
                AddressMessages::FitPointerMovesImageEnd,
                UString("The FIT pointer of the last VTF leads nowhere, but the one at the end of the image "
                        "does, so the image ends at 4 GB"),
                index);
            imageState.addressDiff = imageEndDiff;
            imageState.fitPointer = imageEndPointer;
            // The pointer lies in the deepest item holding all four of its bytes, or in the root itself: the last
            // volume can end inside it
            const UINT32 pointerBase = (UINT32)openedImage.size() - INTEL_FIT_POINTER_OFFSET;
            imageState.fitPointerSource = model->findByBase(pointerBase);
            while (imageState.fitPointerSource.isValid()
                   && (UINT64)model->base(imageState.fitPointerSource)
                           + model->fullSize(imageState.fitPointerSource)
                       < (UINT64)pointerBase + sizeof(UINT32))
                imageState.fitPointerSource = model->parent(imageState.fitPointerSource);
            if (!imageState.fitPointerSource.isValid())
                imageState.fitPointerSource = index;
            imageState.fitPointerField = pointerBase - model->base(imageState.fitPointerSource);
        }
    }

    // The image's place in the address space is final here, and references by address resolve through it
    ADDRESS_MAPPING_RECORD mappingRecord = { };
    mappingRecord.addressDiff = imageState.addressDiff;
    model->addRecord(index, mappingRecord);
    // The CPU runs its first instructions from the volume holding the last VTF
    addRecoveryPath(model->findParentOfType(imageState.lastVtf, Types::Volume),
                    RecoveryPathReasons::ResetVectorVolume);

    // Parse reset vector data
    parseResetVectorData(imageState.lastVtf);

    splitExecutableAtFit(*this);
    if (nonPiParsing)
        followIntelFit(*this, index);

    // Check protected ranges
    checkProtectedRanges(*this, index);

    // Check TE and PE32 images to have their base where they lie, and pin those that run in place
    checkImageBases(index, imageState.addressDiff);

    return U_SUCCESS;
}

bool FfsParser::fitSignatureAt(const UINT32 address, const UINT64 diff) const
{
    UINT64 signature = 0;
    return address >= diff
        && ByteReader(openedImage).read(address - diff, signature)
        && signature == INTEL_FIT_SIGNATURE;
}

// With the last VTF ending at 4 GB, the FIT pointer at its end leads to a FIT
bool FfsParser::lastVtfLeadsToFit() const
{
    if (!imageState.lastVtf.isValid() || model->compressed(imageState.lastVtf))
        return false;
    const UByteArray body = model->body(imageState.lastVtf);
    UINT32 pointer = 0;
    return body.size() >= INTEL_FIT_POINTER_OFFSET
        && ByteReader(body).read(body.size() - INTEL_FIT_POINTER_OFFSET, pointer)
        && fitSignatureAt(pointer,
                          0x100000000ULL - model->base(imageState.lastVtf) - model->fullSize(imageState.lastVtf));
}

USTATUS FfsParser::parseResetVectorData(const UModelIndex & vtf)
{
    // Sanity check
    if (!vtf.isValid())
        return U_SUCCESS;

    // Check VTF to have enough space at the end to fit Reset Vector Data
    const UByteArray data = model->full(vtf);
    X86_RESET_VECTOR_DATA resetVectorData;
    if ((UINT32)data.size() < sizeof(X86_RESET_VECTOR_DATA)
        || !ByteReader(data).read(data.size() - sizeof(X86_RESET_VECTOR_DATA), resetVectorData))
        return U_SUCCESS;
    const UINT8* ap = resetVectorData.ApEntryVector;
    const UINT8* reset = resetVectorData.ResetVector;

    // Add info
    UString info = usprintf("\nAP entry vector: %02X %02X %02X %02X %02X %02X %02X %02X\n"
                            "Reset vector: %02X %02X %02X %02X %02X %02X %02X %02X\n"
                            "PEI core entry point: %08Xh\n"
                            "AP startup segment: %08Xh\n"
                            "Boot FV base address: %08Xh\n",
                            ap[0], ap[1], ap[2], ap[3], ap[4], ap[5], ap[6], ap[7], reset[0], reset[1], reset[2],
                            reset[3], reset[4], reset[5], reset[6], reset[7], resetVectorData.PeiCoreEntryPoint,
                            resetVectorData.ApStartupSegment, resetVectorData.BootFvBaseAddress);

    model->addInfo(vtf, info);

    // The first instruction jumps to the startup code, behind two NOPs or a WBINVD at most
    const UINT32 resetField = (UINT32)(data.size() - sizeof(X86_RESET_VECTOR_DATA));
    const bool skipped = (reset[0] == 0x90 && reset[1] == 0x90) || (reset[0] == 0x0F && reset[1] == 0x09);
    const UINT32 jump = skipped ? 2 : 0;
    const UINT8 jumpWidth = reset[jump] == 0xE9 ? 2 : reset[jump] == 0xEB ? 1 : 0;
    const UINT32 distance = jumpWidth == 2 ? reset[jump + 1] | reset[jump + 2] << 8 : reset[jump + 1];
    if (jumpWidth != 0)
        addFoundReference(vtf, resetField + offsetof(X86_RESET_VECTOR_DATA, ResetVector) + jump + 1, jumpWidth,
                          distance, ReferenceEncodings::RelativeJump, ReferencePurposes::ResetVector);
    addFoundReference(vtf, resetField + offsetof(X86_RESET_VECTOR_DATA, PeiCoreEntryPoint), sizeof(UINT32),
                      resetVectorData.PeiCoreEntryPoint, ReferenceEncodings::PhysicalAddress,
                      ReferencePurposes::PeiCoreEntryPoint);
    addFoundReference(vtf, resetField + offsetof(X86_RESET_VECTOR_DATA, BootFvBaseAddress), sizeof(UINT32),
                      resetVectorData.BootFvBaseAddress, ReferenceEncodings::PhysicalAddress,
                      ReferencePurposes::BootVolume);
    addFoundReference(vtf, resetField + offsetof(X86_RESET_VECTOR_DATA, ApStartupSegment), sizeof(UINT32),
                      resetVectorData.ApStartupSegment, ReferenceEncodings::StartupPage,
                      ReferencePurposes::ApStartupCode);
    return U_SUCCESS;
}

// Older firmware has code or text where others have these fields, so a field is a reference only if it leads to an
// item. A field of FFh bytes isn't set, though the last byte below 4 GB has that address
void FfsParser::addFoundReference(const UModelIndex & source, const UINT32 field, const UINT8 width,
                                  const UINT64 value, const UINT8 encoding, const UINT8 purpose)
{
    REFERENCE_RECORD referenceRecord = { };
    referenceRecord.value = value;
    referenceRecord.field = field;
    referenceRecord.width = width;
    referenceRecord.encoding = encoding;
    ReferenceTarget target;
    if (value != 0xFFFFFFFF && resolveReference(model, source, referenceRecord, target))
        (void)addReference(source, field, width, value, encoding, purpose);
}

// The AMD directories the PSP reads first: those the embedded firmware structure or a combo directory names
static bool isFirstLevelDirectoryCookie(const UINT32 cookie)
{
    return cookie == AMD_PSP_DIRECTORY_HEADER_SIGNATURE
        || cookie == AMD_BIOS_HEADER_SIGNATURE
        || cookie == AMD_PSP_COMBO_DIRECTORY_HEADER_SIGNATURE
        || cookie == AMD_PSP_BHD2_DIRECTORY_HEADER_SIGNATURE;
}

// The firmware finds a volume outside files, and a region of an Intel image, at its address, so neither may move;
// data between them that the parser can't explain stays where it is too. Nothing in a file or section is found
// that way, and images there or found by brute-force search elsewhere are not the platform's layout
void FfsParser::addPlacementRecords(const UModelIndex & index)
{
    if (!index.isValid() || bruteForceImages.count(index.internalPointer()) > 0)
        return;
    const UINT8 type = model->type(index);
    if (type == Types::File || type == Types::Section)
        return;

    const UINT8 subtype = model->subtype(index);
    const UModelIndex parent = model->parent(index);
    const UINT8 parentType = parent.isValid() ? model->type(parent) : (UINT8)0;
    const UINT8 parentSubtype = parent.isValid() ? model->subtype(parent) : (UINT8)0;
    if (type == Types::Volume && model->inImage(index)) {
        addPin(index, PinReasons::LocatedByAddress);
    }
    else if (type == Types::Region) {
        if (parentType == Types::Image && parentSubtype == Subtypes::IntelImage) {
            addPin(index, PinReasons::LocatedByAddress);
            // The chipset reads the descriptor at reset, and the ME starts from its region before the CPU does
            if (subtype == Subtypes::DescriptorRegion)
                addRecoveryPath(index, RecoveryPathReasons::Descriptor);
            else if (subtype == Subtypes::MeRegion)
                addRecoveryPath(index, RecoveryPathReasons::MeRegion);
        }
        // The descriptor names no purpose for the reserved regions
        if (subtype == Subtypes::Reserved1Region || subtype == Subtypes::Reserved2Region)
            addPin(index, PinReasons::NotUnderstood, NotUnderstoodCauses::UnknownRegion);
    }
    // The PSP finds the embedded firmware structure at fixed offsets and reads the first-level directories it
    // names; a directory with a region of its own is kept whole through that region
    else if (type == Types::DirectoryTable && subtype == Subtypes::FirmwareEntryTable) {
        addRecoveryPath(index, RecoveryPathReasons::AmdEmbeddedFirmware);
    }
    else if (type == Types::DirectoryRegion
             && (subtype == Subtypes::PspL1DirectoryRegion || subtype == Subtypes::BiosL1DirectoryRegion)) {
        addRecoveryPath(index, RecoveryPathReasons::AmdDirectory);
    }
    else if (type == Types::DirectoryTable && parentType != Types::DirectoryRegion) {
        const UByteArray header = model->header(index);
        UINT32 cookie = 0;
        if (ByteReader(header).read(0, cookie) && isFirstLevelDirectoryCookie(cookie))
            addRecoveryPath(index, RecoveryPathReasons::AmdDirectory);
    }
    else if (type == Types::Padding
             && subtype == Subtypes::DataPadding
             && (parentType == Types::Image
                 || (parentType == Types::Region && parentSubtype == Subtypes::BiosRegion))) {
        addPin(index, PinReasons::NotUnderstood, NotUnderstoodCauses::DataPadding);
    }

    for (int i = 0; i < model->rowCount(index); i++)
        addPlacementRecords(model->index(i, 0, index));
}

// Called for a record that doesn't fit: the item's last place goes to a pin, as the builder can't update facts
// it doesn't know, so the item stays where it is. Only the first record left out finds that place free
// The uncompressed volumes that hold files other than pad files, in tree order. Items marked for removal are in
// the tree a second time, in the image the brute-force search found at their place
static void findVolumesWithFiles(const TreeModel* model, const UModelIndex & index,
                                 std::vector<UModelIndex> & volumes)
{
    if (model->compressed(index) || model->action(index) == Actions::Remove)
        return;

    bool hasFiles = false;
    for (int i = 0; i < model->rowCount(index) && !hasFiles; i++) {
        const UModelIndex child = model->index(i, 0, index);
        hasFiles = model->type(child) == Types::File && model->subtype(child) != EFI_FV_FILETYPE_PAD;
    }
    if (hasFiles && model->type(index) == Types::Volume)
        volumes.push_back(index);
    for (int i = 0; i < model->rowCount(index); i++)
        findVolumesWithFiles(model, model->index(i, 0, index), volumes);
}

// Whether two volumes of one size differ only by the distance between them: in 32-bit addresses, in the
// checksums of the volume and of its files, and in the startup segment, which counts 4 KB pages
static bool relocatedVolumes(const TreeModel* model, const UModelIndex & volume, const UByteArray & first,
                             const UByteArray & second, const UINT32 distance)
{
    if (model->subtype(volume) == Subtypes::PhoenixVolume) // Its checksums are in other places
        return false;

    std::set<UINT32> checksums;
    const UINT32 volumeChecksum = offsetof(EFI_FIRMWARE_VOLUME_HEADER, Checksum);
    checksums.insert(volumeChecksum);
    checksums.insert(volumeChecksum + 1);
    for (int i = 0; i < model->rowCount(volume); i++) {
        const UModelIndex file = model->index(i, 0, volume);
        if (model->type(file) != Types::File)
            continue;
        const UINT32 fileChecksums =
            model->base(file) - model->base(volume) + offsetof(EFI_FFS_FILE_HEADER, IntegrityCheck);
        checksums.insert(fileChecksums);
        checksums.insert(fileChecksums + 1);
    }

    const UINT32 size = (UINT32)first.size();
    const ByteReader firstReader(first);
    const ByteReader secondReader(second);
    const UINT32 startupSegment =
        size - (sizeof(X86_RESET_VECTOR_DATA) - offsetof(X86_RESET_VECTOR_DATA, ApStartupSegment));
    UINT32 next = 0; // The first byte no address found so far covers
    for (UINT32 i = 0; i < size; i++) {
        if (i < next || first[i] == second[i])
            continue;
        UINT32 firstValue = 0;
        UINT32 secondValue = 0;
        bool explained = false;
        for (UINT32 start = std::max(next, i < 3 ? 0 : i - 3); start <= i && !explained; start++) {
            if (firstReader.read(start, firstValue) && secondReader.read(start, secondValue))
                explained = secondValue - firstValue == distance;
            if (explained)
                next = start + sizeof(UINT32);
        }
        if (!explained && i >= startupSegment && i < startupSegment + sizeof(UINT32)) {
            explained = firstReader.read(startupSegment, firstValue)
                && secondReader.read(startupSegment, secondValue)
                && secondValue - firstValue == distance / 0x1000;
            next = startupSegment + sizeof(UINT32);
        }
        if (!explained && checksums.find(i) == checksums.end())
            return false;
    }
    return true;
}

void FfsParser::findVolumeCopies(const UModelIndex & index)
{
    // Copies have the same file system GUID and size. The volumes of each group are compared with each other, so
    // only its first ones are taken
    const size_t maxGroupSize = 32;
    std::vector<UModelIndex> volumes;
    findVolumesWithFiles(model, index, volumes);
    std::map<std::pair<std::string, UINT32>, std::vector<UModelIndex>> groups;
    for (size_t i = 0; i < volumes.size(); i++) {
        const UByteArray guid =
            model->header(volumes[i]).mid(offsetof(EFI_FIRMWARE_VOLUME_HEADER, FileSystemGuid), sizeof(EFI_GUID));
        std::vector<UModelIndex> & group =
            groups[std::make_pair(std::string(guid.constData(), guid.size()), model->fullSize(volumes[i]))];
        if (group.size() < maxGroupSize)
            group.push_back(volumes[i]);
    }

    UINT32 copied = 0;
    UINT32 nearest = 0xFFFFFFFF;
    UINT32 farthest = 0;
    std::map<std::pair<std::string, UINT32>, std::vector<UModelIndex>>::const_iterator group;
    for (group = groups.begin(); group != groups.end(); ++group) {
        const std::vector<UModelIndex> & members = group->second;
        if (members.size() < 2)
            continue;
        std::vector<UByteArray> data;
        for (size_t i = 0; i < members.size(); i++)
            data.push_back(model->full(members[i]));

        std::vector<bool> counted(members.size(), false);
        for (size_t i = 0; i < members.size(); i++) {
            bool first = !counted[i];
            for (size_t j = i + 1; j < members.size(); j++) {
                const UINT32 firstBase = model->base(members[i]);
                const UINT32 secondBase = model->base(members[j]);
                const bool same = data[i] == data[j];
                if (!same && !relocatedVolumes(model, members[i], data[i], data[j], secondBase - firstBase))
                    continue;
                addVolumeCopy(members[i], secondBase, !same);
                addVolumeCopy(members[j], firstBase, !same);
                counted[j] = true;
                copied += first ? 1 : 0;
                first = false;
                const UINT32 distance = secondBase > firstBase ? secondBase - firstBase : firstBase - secondBase;
                nearest = std::min(nearest, distance);
                farthest = std::max(farthest, distance);
            }
        }
    }
    if (copied == 0)
        return;
    const UString distances =
        nearest == farthest ? usprintf("%Xh", nearest) : usprintf("%Xh to %Xh", nearest, farthest);
    msgInfo(AddressMessages::VolumeCopies,
            usprintf("The image holds copies of %u volume%s, ", copied, copied == 1 ? "" : "s")
                + distances
                + UString(" bytes apart"),
            index);
}

void FfsParser::addVolumeCopy(const UModelIndex & volume, const UINT32 base, const bool relocated)
{
    VOLUME_COPY_RECORD copyRecord = { };
    copyRecord.base = base;
    copyRecord.relocated = relocated;
    if (addRecord(volume, copyRecord))
        model->addInfoLine(volume,
                           usprintf("Copy of the volume at base %Xh%s", base, relocated ? ", relocated" : ""));
}

void FfsParser::addDeferredReferences()
{
    for (size_t i = 0; i < deferredReferences.size(); i++) {
        const REFERENCE_RECORD & reference = deferredReferences[i].second;
        (void)addReference(deferredReferences[i].first, reference.field, reference.width, reference.value,
                           reference.encoding);
    }
    deferredReferences.clear();
}

// The relocations of an image, as its parser recorded them
static UINT8 imageRelocations(const TreeModel* model, const UModelIndex & index)
{
    IMAGE_RELOCATIONS_RECORD relocationsRecord = { };
    return model->record(index, relocationsRecord) ? relocationsRecord.relocations : (UINT8)ImageRelocations::None;
}

// A TE image and the address its data lies at
struct TeImageBase {
    UModelIndex index;
    UINT32 address;
    UINT32 original;
    UINT32 adjusted;
};

// The images of a volume that are linked one distance away from where they lie, and those of them that a top swap
// explains
struct TeImagesAtDistance {
    UINT32 images;
    UINT32 swapped;
};

// Images are linked by their adjusted base or by their original one, and a volume is moved as a whole. Finds the
// distance most images share by either base: of equals none at all, then a top swap, then one of adjusted bases
static UINT32 commonTeDistance(const std::vector<TeImageBase> & images, TeImagesAtDistance & common)
{
    std::map<UINT32, TeImagesAtDistance> distances;
    for (size_t i = 0; i < images.size(); i++) {
        const UINT32 bases[] = { images[i].adjusted, images[i].original };
        for (size_t b = 0; b < (images[i].adjusted == images[i].original ? 1 : 2); b++) {
            TeImagesAtDistance & at = distances[bases[b] - images[i].address];
            at.images++;
            if (topSwapped(images[i].address, bases[b]))
                at.swapped++;
        }
    }

    UINT32 distance = 0;
    common = distances[0];
    for (size_t i = 0; i < 2 * images.size(); i++) {
        const TeImageBase & image = images[i % images.size()];
        const UINT32 candidate = (i < images.size() ? image.adjusted : image.original) - image.address;
        const TeImagesAtDistance & at = distances[candidate];
        if (at.images > common.images
            || (at.images == common.images
                && distance != 0
                && at.swapped == at.images
                && common.swapped != common.images)) {
            distance = candidate;
            common = at;
        }
    }
    return distance;
}

USTATUS FfsParser::checkImageBases(const UModelIndex & index, const UINT64 diff)
{
    if (!index.isValid())
        return U_INVALID_PARAMETER;

    // Take the images by volume, in tree order
    std::vector<UModelIndex> teImages;
    findImagesWithBases(index, diff, teImages);
    std::vector<std::pair<UModelIndex, std::vector<UModelIndex>>> volumes;
    std::map<UModelIndex, size_t> volumeNumbers;
    for (size_t i = 0; i < teImages.size(); i++) {
        const UModelIndex volume = model->findParentOfType(teImages[i], Types::Volume);
        const std::map<UModelIndex, size_t>::const_iterator known = volumeNumbers.find(volume);
        if (volume.isValid() && known != volumeNumbers.end()) {
            volumes[known->second].second.push_back(teImages[i]);
            continue;
        }
        volumeNumbers[volume] = volumes.size();
        volumes.push_back(std::make_pair(volume, std::vector<UModelIndex>(1, teImages[i])));
    }

    for (size_t v = 0; v < volumes.size(); v++) {
        // An image linked at 0 without relocations has no address to correct, so its base says nothing about where
        // it runs. One with relocations needs them applied first
        std::vector<TeImageBase> linked;
        for (size_t i = 0; i < volumes[v].second.size(); i++) {
            const UModelIndex & image = volumes[v].second[i];
            TE_IMAGE_SECTION_RECORD teRecord = { };
            (void)model->record(image, teRecord);
            if (teRecord.originalImageBase != 0) {
                const TeImageBase base = { image, (UINT32)(diff + model->base(image) + model->headerSize(image)),
                                           teRecord.originalImageBase, teRecord.adjustedImageBase };
                linked.push_back(base);
            }
            else if (imageRelocations(model, image) == ImageRelocations::None) {
                model->addInfoLine(image, UString("Link address: 0h, no relocations"));
            }
            else {
                model->addInfoLine(image, UString("Link address: 0h, has relocations"));
                msgWarning(AddressMessages::TeLinkedAtZero,
                           UString("TE image is linked at 0, but has relocations"), image);
            }
        }
        if (linked.empty())
            continue;

        // The images of a volume linked for one other place of it are reported once, on the volume
        TeImagesAtDistance common = { };
        const UINT32 commonDistance = commonTeDistance(linked, common);
        const bool together = common.images > 1;
        const bool commonSwap = common.swapped == common.images;
        if (together && commonDistance != 0 && !commonSwap) {
            const size_t total = volumes[v].second.size();
            const UINT32 address = (UINT32)(diff + model->base(volumes[v].first));
            UString images = usprintf("All %u", common.images);
            if (common.images != total)
                images = usprintf("%u of %u", common.images, (UINT32)total);
            else if (total == 2)
                images = UString("Both");
            const UString atZero =
                total > linked.size() ? usprintf(" (%u linked at 0)", (UINT32)(total - linked.size())) : UString();
            const UString linkedElsewhere =
                usprintf(" TE images of the volume are linked for volume address %Xh, but the volume is at %Xh",
                         address + commonDistance, address);
            msgWarning(AddressMessages::VolumeLinkedElsewhere, images + linkedElsewhere + atZero,
                       volumes[v].first);
        }

        for (size_t i = 0; i < linked.size(); i++) {
            const TeImageBase & image = linked[i];
            const UINT32 byOriginal = image.original - image.address;
            const UINT32 byAdjusted = image.adjusted - image.address;
            const bool sharesDistance = together && (byOriginal == commonDistance || byAdjusted == commonDistance);
            UINT32 distance = sharesDistance ? commonDistance : byOriginal == 0 ? 0 : byAdjusted;
            bool swap = sharesDistance && commonSwap;
            // An image with no others to compare it with is judged by its own two bases
            if (!together && distance != 0) {
                swap = topSwapped(image.address, image.original) || topSwapped(image.address, image.adjusted);
                if (topSwapped(image.address, image.original))
                    distance = byOriginal;
            }

            TE_IMAGE_BASE_TYPE_RECORD baseTypeRecord = { };
            baseTypeRecord.imageBaseType = EFI_IMAGE_TE_BASE_OTHER;
            if (distance == 0 || swap) {
                baseTypeRecord.imageBaseType =
                    byOriginal == distance ? EFI_IMAGE_TE_BASE_ORIGINAL : EFI_IMAGE_TE_BASE_ADJUSTED;
                UString linkAddress = usprintf("Link address: %Xh, valid", image.address + distance);
                if (distance != 0)
                    linkAddress += UString(" after a top swap");
                model->addInfoLine(image.index, linkAddress);
                if (together && !sharesDistance)
                    msgWarning(AddressMessages::TeLinkedUnlikeOthers,
                               UString("TE image is linked for its own address, but others of its volume aren't"),
                               image.index);
            }
            else {
                model->addInfoLine(image.index,
                                   usprintf("Link address: %Xh, but the image is at %Xh", image.address + distance,
                                            image.address));
                if (!sharesDistance)
                    msgWarning(AddressMessages::TeLinkedElsewhere,
                               usprintf("TE image is linked for address %Xh, but is at %Xh",
                                        image.address + distance, image.address),
                               image.index);
            }

            // The base type needs the image's address, so it is learned here, after the image's own record
            model->addRecord(image.index, baseTypeRecord);
            if (baseTypeRecord.imageBaseType != EFI_IMAGE_TE_BASE_OTHER)
                addPin(image.index, PinReasons::RunsInPlace, imageRelocations(model, image.index));
        }
    }
    return U_SUCCESS;
}

// Finds the uncompressed TE images, and pins the uncompressed PE32 images that run in place
void FfsParser::findImagesWithBases(const UModelIndex & index, const UINT64 diff,
                                    std::vector<UModelIndex> & teImages)
{
    if (model->compressed(index) == false && model->type(index) == Types::Section) {
        if (model->subtype(index) == EFI_SECTION_TE) {
            teImages.push_back(index);
        }
        // A PE32 image linked for where it lies, now or after a top swap, runs in place
        else if (model->subtype(index) == EFI_SECTION_PE32) {
            PE32_IMAGE_SECTION_RECORD peRecord = { };
            if (model->record(index, peRecord)) {
                const UINT64 address = diff + model->base(index) + model->headerSize(index);
                if (peRecord.imageBase == address || topSwapped(address, peRecord.imageBase))
                    addPin(index, PinReasons::RunsInPlace, imageRelocations(model, index));
            }
        }
    }

    for (int i = 0; i < model->rowCount(index); i++)
        findImagesWithBases(model->index(i, 0, index), diff, teImages);
}

// Brute-force search finds Intel and AMD images in data of the image, which the image's own address mapping
// doesn't apply to, so no item below one gets CPU addresses
USTATUS FfsParser::addInfoRecursive(const UModelIndex & index, bool enableCpuAddresses, bool cpuAddressesAllowed)
{
    // Sanity check
    if (!index.isValid())
        return U_INVALID_PARAMETER;
    if (bruteForceImages.count(index.internalPointer()) > 0)
        cpuAddressesAllowed = false;

    // Add tail size for elements with non-empty tails
    if (!model->hasEmptyTail(index)) {
        UINT32 tailSize = model->tailSize(index);
        model->addInfo(index, usprintf("Tail size: %Xh (%u)\n", tailSize, tailSize), false);
    }

    // Add body size for elements with non-empty bodies
    if (!model->hasEmptyBody(index)) {
        UINT32 bodySize = model->bodySize(index);
        model->addInfo(index, usprintf("Body size: %Xh (%u)\n", bodySize, bodySize), false);
    }

    // Add header size for elements with non-empty headers
    if (!model->hasEmptyHeader(index)) {
        UINT32 headerSize = model->headerSize(index);
        model->addInfo(index, usprintf("Header size: %Xh (%u)\n", headerSize, headerSize), false);
    }

    // Add full size for all elements
    {
        UINT32 fullSize = model->fullSize(index);
        model->addInfo(index, usprintf("Full size: %Xh (%u)\n", fullSize, fullSize), false);
        if (fullSize == 0)
            msgWarning(ImageMessages::ZeroSizeItem, UString("Tree item of zero size"), index);
    }

    // Add offset
    model->addInfo(index, usprintf("Offset: %Xh\n", model->offset(index)), false);

    // Add current base if the element is not compressed
    // or it's compressed, but its parent isn't
    if ((!model->compressed(index)) || (index.parent().isValid() && !model->compressed(index.parent()))) {
        ADDRESS_MAPPING_RECORD mappingRecord = { };
        if (!enableCpuAddresses)
            enableCpuAddresses =
                (model->type(index) == Types::Image && model->subtype(index) == Subtypes::UefiImage)
                || (model->type(index) == Types::Region && model->subtype(index) == Subtypes::BiosRegion)
                || (model->type(index) == Types::CpdPartition && model->record(index, mappingRecord));
        if (enableCpuAddresses && cpuAddressesAllowed) {
            // Add physical address of the whole item or its header and data portions separately
            const UINT64 address = itemAddress(index);
            if (address <= 0xFFFFFFFFUL) {
                UINT32 headerSize = model->headerSize(index);
                if (headerSize) {
                    if (!model->hasEmptyBody(index))
                        model->addInfo(index, usprintf("Data address: %08Xh\n", (UINT32)address + headerSize),
                                       false);
                    model->addInfo(index, usprintf("Header address: %08Xh\n", (UINT32)address), false);
                }
                else {
                    model->addInfo(index, usprintf("Address: %08Xh\n", (UINT32)address), false);
                }
            }
        }
        // Add base, and both places of an item across the cut of split data
        const std::vector<std::pair<UINT32, UINT32>> ranges = model->imageRanges(index);
        if (ranges.size() == 2) {
            ItemInfo splitInfo;
            splitInfo.phrases("Split",
                              usprintf("%Xh bytes at base %Xh, %Xh bytes at base %Xh", ranges[0].second,
                                       ranges[0].first, ranges[1].second, ranges[1].first));
            model->addInfo(index, splitInfo.toString(), false);
        }
        model->addInfo(index, usprintf("Base: %Xh\n", model->base(index)), false);
    }

    // TODO: add Fixed information once the new builder is ready
    // model->addInfo(index, usprintf("Fixed: %s\n", model->fixed(index) ? "Yes" : "No"), false);

    // Process child items
    for (int i = 0; i < model->rowCount(index); i++) {
        addInfoRecursive(index.model()->index(i, 0, index), enableCpuAddresses, cpuAddressesAllowed);
    }

    return U_SUCCESS;
}

void FfsParser::outputInfo(void)
{
    // Show ffsParser's messages
    const std::vector<Message> messages = getMessages();
    for (size_t i = 0; i < messages.size(); i++)
        std::cout << static_cast<const char*>(messageToUString(model, messages[i]).toLocal8Bit()) << std::endl;

    // Get security info
    UString secInfo = getSecurityInfo();
    if (!secInfo.isEmpty()) {
        std::cout << "---------------------------------------------------------------------------" << std::endl;
        std::cout << "Security Info" << std::endl;
        std::cout << "---------------------------------------------------------------------------" << std::endl;
        std::cout << static_cast<const char*>(secInfo.toLocal8Bit()) << std::endl;
    }
}
