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
      progressCallback(NULL),
      progressContext(NULL),
      progressPhase(ParsePhaseFirstPass),
      progressDone(0)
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
    bruteForceState = BruteForceState();
    if (progressCallback != NULL) {
        bruteForceState.progress = bruteForceProgressHook;
        bruteForceState.progressOwner = this;
    }
    progressPhase = ParsePhaseFirstPass;
    progressDone = 0;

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
            result = performSecondPass(*this, root);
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
        performBruteForcePass(*this, bruteForceState, root);
        if (result != U_SUCCESS && !bruteForceState.finds.empty()) {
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

    addDeferredReferences(*this);

    if (root.isValid())
        findVolumeCopies(*this, root);

    // The tree is whole here, brute-force finds included, so an item's place among its parents is final
    if (root.isValid())
        addPlacementRecords(*this, root);

    addInfoRecursive(*this, root);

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
    return progressCallback(progressContext, phase, std::min(done, total), total);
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

// The brute-force search reports its progress through this hook, as it doesn't know the class
bool FfsParser::bruteForceProgressHook(void* parser, const UINT64 done, const UINT64 total)
{
    return static_cast<FfsParser*>(parser)->reportProgress(ParsePhaseBruteForce, done, total);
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
