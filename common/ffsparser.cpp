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
#include "addresses.h"
#include "messages.h"
#include "rawarea.h"
#include "updatepackage.h"

#include <map>
#include <set>
#include <algorithm>
#include <iostream>
#include <iterator>

#include "formats/uefi/uefi_capsule.h"
#include "formats/amd/amd_psp_signature.h"
#include "formats/ami/ami_nvar.h"
#include "formats/controllers/ene_firmware.h"
#include "formats/coreboot/coreboot_cbfs.h"
#include "formats/coreboot/coreboot_flash_map.h"
#include "formats/coreboot/coreboot_vboot.h"
#include "formats/dell/dell_hash_table.h"
#include "formats/dell/dell_sist_block.h"
#include "formats/dell/dell_volume_hash_table.h"
#include "formats/hp/hp_boot_block.h"
#include "formats/hp/hp_boot_copy.h"
#include "formats/hp/hp_copy_table.h"
#include "formats/hp/hp_hash_table_signature.h"
#include "formats/hp/hp_signature_page.h"
#include "formats/hp/hp_volume_blocks.h"
#include "formats/hp/hp_volume_signature.h"
#include "formats/insyde/insyde_sbb_digest.h"
#include "formats/insyde/insyde_stored_file.h"
#include "formats/intel/intel_cpd_hashes.h"
#include "formats/intel/intel_fsp.h"
#include "formats/misc/fasr_manifest.h"
#include "formats/intel/intel_pfr.h"
#include "formats/intel/intel_bios_guard.h"
#include "formats/intel/intel_ppam.h"
#include "formats/lenovo/lenovo_obb_digest.h"
#include "formats/lenovo/lenovo_tcpa_block.h"
#include "formats/microsoft/microsoft_slic.h"
#include "formats/uefi/uefi_pcd_database.h"
#include "formats/uefi/uefi_build_path.h"
#include "utility.h"

#include "parserinvariants.h"
#include "protectedranges.h"
#include "resumemodules.h"
#include "wantedsamples.h"

FfsParser::FfsParser(TreeModel* treeModel)
    : context(treeModel),
      progressCallback(NULL),
      progressContext(NULL),
      progressPhase(ParsePhaseFirstPass),
      progressDone(0)
{
    context.firstPassProgress = firstPassProgressHook;
    context.firstPassProgressOwner = this;
}

UString FfsParser::getSecurityInfo() const
{
    return context.securityInfo;
}

std::vector<std::pair<UString, UByteArray>> FfsParser::getPublicKeys() const
{
    return context.bootGuardKeys;
}

// Firmware image parsing functions
USTATUS FfsParser::parse(const UByteArray & buffer)
{
    UModelIndex root;

    // Reset global parser state
    context.reset(buffer);
    bruteForceState = BruteForceState();
    if (progressCallback != NULL) {
        bruteForceState.progress = bruteForceProgressHook;
        bruteForceState.progressOwner = this;
    }
    progressPhase = ParsePhaseFirstPass;
    progressDone = 0;
    findCorebootFlashAreas(context);

    // Parse input buffer
    USTATUS result = performFirstPass(buffer, root);
    // The parts of an update package have no place in the flash yet, so what follows from one isn't known
    const bool isPackage = isUpdatePackage(*context.model, root);
    if (result == U_SUCCESS && !isPackage) {
        // These checks need no addresses
        verifyDellHashTables(context);
        verifyDellSistBlocks(context);
        verifyHpSignaturePages(context, root);
        verifyHpBootBlocks(context);
        verifyHpCopies(context);
        verifyHpHashTableSignatures(context);
        verifyHpVolumeSignatures(context, root);
        verifyHpBootCopies(context, root);
        verifyHpVolumeBlocks(context, root);
        verifyVbootBlocks(context);
        verifyCbfsHeaders(context);
        verifyInsydeStoredFiles(context);
        verifyPfrBlocks(context);
        verifySlicMarkers(context);
        verifyIntelPpamManifests(context);
        verifyIntelBiosGuardScripts(context);
        verifyCseBootPolicies(context);
        verifyCseDefaultFiles(context);
        verifyPspSignatures(context);
        verifyFasrManifests(context);
        tellCurrentNvarStore(context);
        const bool hasAddresses = hasKnownAddresses(context);
        if (hasAddresses) {
            progressPhase = ParsePhaseSecondPass;
            (void)reportProgress(ParsePhaseSecondPass, 0, 1);
            result = performSecondPass(context, root);
            (void)reportProgress(ParsePhaseSecondPass, 1, 1);
        }
        // Only x86 firmware starts from a Volume Top File, and an image without a SEC core isn't a whole
        // firmware image, so a missing VTF is a problem only next to x86 code in a SEC core
        const bool hasTopFile = context.imageState.lastVtf.isValid()
            || context.imageState.bootBlock.isValid()
            || context.imageState.cutFlashEnd != 0;
        if (!hasTopFile && context.imageState.x86SecCoreFound) {
            context.msgError(ImageMessages::VolumeTopFileMissing,
                             UString("Not a single Volume Top File is found, the image may be corrupted"));
        }
        if (!hasAddresses)
            checkUnmappedProtectedRanges(context, root);
        verifyIntelFspManifests(context);
        verifyDellVolumeHashTables(context);
        verifyLenovoTcpaBlocks(context);
        verifyLenovoObbDigests(context);
        if (hasAddresses)
            verifyInsydeSbbDigests(context);
        // The brute-force search takes other data for microcode at times, so its finds don't count
        askForSample(context);
    }

    // The brute-force search goes before the info, so its finds get their offsets and addresses too. Data the
    // first pass failed on can still hold items, and an image with finds counts as parsed, as they are shown
    if (context.bruteForce && root.isValid()) {
        progressPhase = ParsePhaseBruteForce;
        performBruteForcePass(context, bruteForceState, root);
        if (result != U_SUCCESS && !bruteForceState.finds.empty()) {
            context.msgError(ImageMessages::ParsingFailed,
                             UString("Image parsing failed with error ")
                                 + errorCodeToUString(result)
                                 + UString(", the brute-force search found items in it"));
            result = U_SUCCESS;
        }
    }

    verifyEneFirmware(context);
    listPcdTokens(context);
    nameBuiltModules(context);

    addDeferredReferences(context);

    // The tree is whole here, brute-force finds included, so an item's place among its parents is final
    if (root.isValid() && !isPackage) {
        findVolumeCopies(context, root);
        addPlacementRecords(context, root);
        pinUnknownMicrocode(context, root);
    }
    if (root.isValid()) {
        findCoveredItems(context.model, root, context.untrustedSignatures);
        setOwnResults(context.model, context.ownResults);
    }
    if (root.isValid() && !isPackage) {
        reportUncoveredVolumes(context, root);
        reportUnsignedHashes(context, root);
        reportWritableExecutables(context);
        reportResumeModules(context);
    }

    addInfoRecursive(context, root);

    // Make sure all parsers upheld the invariants from parserinvariants.h, tell the user if they didn't
    progressPhase = ParsePhaseTreeCheck;
    (void)reportProgress(ParsePhaseTreeCheck, 0, 1);
    if (root.isValid())
        verifyParserInvariants(buffer);
    (void)reportProgress(ParsePhaseTreeCheck, 1, 1);
    return result;
}

// A search that the callback stops returns at the next point where the tree is whole
bool FfsParser::reportProgress(const UINT8 phase, const UINT64 done, const UINT64 total)
{
    if (progressCallback == NULL)
        return true;
    return progressCallback(progressContext, phase, std::min(done, total), total);
}

// The first pass has gone as far into the image as the end of the furthest item not in compressed data. The
// parsers that run on a find in the brute-force phase are the first pass's, but report nothing then
void FfsParser::firstPassReached(const UModelIndex & index)
{
    if (progressCallback == NULL
        || progressPhase != ParsePhaseFirstPass
        || !index.isValid()
        || context.model->compressed(index))
        return;
    const std::pair<UINT32, UINT32> range = context.model->imageRanges(index).front();
    const UINT64 end = (UINT64)range.first + range.second;
    if (end > progressDone)
        progressDone = end;
    (void)reportProgress(ParsePhaseFirstPass, progressDone, (UINT64)context.openedImage.size());
}

// The context calls the parser through this hook, as it doesn't know the class
void FfsParser::firstPassProgressHook(void* parser, const UModelIndex & index)
{
    static_cast<FfsParser*>(parser)->firstPassReached(index);
}

// The brute-force search reports its progress through this hook, as it doesn't know the class
bool FfsParser::bruteForceProgressHook(void* parser, const UINT64 done, const UINT64 total)
{
    return static_cast<FfsParser*>(parser)->reportProgress(ParsePhaseBruteForce, done, total);
}

void FfsParser::verifyParserInvariants(const UByteArray & buffer)
{
    ParserInvariants invariants(context.model);
    const std::vector<InvariantViolation> violations = invariants.verify(buffer);
    if (violations.empty())
        return;

    // Show the first few violations next to their items, the rest is usually more of the same
    const size_t maxShown = 16;
    for (size_t i = 0; i < violations.size() && i < maxShown; i++) {
        context.msgError(
            ImageMessages::InvariantViolated,
            UString("Parser invariant violated (") + violations[i].rule + UString("): ") + violations[i].text,
            violations[i].index);
    }
    context.msgError(
        ImageMessages::InvariantReport,
        usprintf("%u parser invariant violation(s) found. This is a bug in UEFITool, please report it "
                 "together with this image at https://github.com/LongSoft/UEFITool/issues",
                 (unsigned)violations.size()),
        context.model->index(0, 0));
}

USTATUS FfsParser::performFirstPass(const UByteArray & buffer, UModelIndex & index)
{
    // Sanity check
    if (buffer.isEmpty()) {
        return U_INVALID_PARAMETER;
    }

    // An update package comes first, as what it begins with could be taken for an image
    USTATUS result = parseUpdatePackage(context, buffer, index);
    if (result == U_SUCCESS)
        return result;
    // Try parsing as UEFI Capsule, once the capsule is in the tree its image can't be parsed as another root
    result = parseCapsule(context, buffer, 0, UModelIndex(), index);
    if (result == U_SUCCESS || index.isValid()) {
        return result;
    }
    // Try parsing as some image
    return parseImage(context, buffer, 0, UModelIndex(), index);
}

void FfsParser::outputInfo(void)
{
    // Show ffsParser's messages
    const std::vector<Message> messages = getMessages();
    for (size_t i = 0; i < messages.size(); i++)
        std::cout
            << static_cast<const char*>(messageToUString(context.model, messages[i]).toLocal8Bit())
            << std::endl;

    // Get security info
    UString secInfo = getSecurityInfo();
    if (!secInfo.isEmpty()) {
        std::cout << "---------------------------------------------------------------------------" << std::endl;
        std::cout << "Security Info" << std::endl;
        std::cout << "---------------------------------------------------------------------------" << std::endl;
        std::cout << static_cast<const char*>(secInfo.toLocal8Bit()) << std::endl;
    }
}
