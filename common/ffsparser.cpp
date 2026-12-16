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
#include "acpi.h"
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
      bruteForce(false),
      bruteForceFound(0),
      progressCallback(NULL),
      progressContext(NULL),
      progressPhase(ParsePhaseFirstPass),
      progressDone(0),
      bruteForceSearched(0),
      bruteForceQueued(0),
      bruteForceStopped(false)
{
    nvramParser = new NvramParser(treeModel, this);
}

// Destructor
FfsParser::~FfsParser()
{
    delete nvramParser;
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

// Whether a volume cut short by the end of its data can only be missing free space: in a scratch tree,
// its header and the files that are there parse, and its free space is empty up to the cut
bool FfsParser::onlyFreeSpaceIsCutOff(const UByteArray & volume)
{
    TreeModel scratchModel;
    FfsParser scratchParser(&scratchModel);
    UModelIndex volumeIndex;
    VOLUME_RECORD volumeRecord;
    if (scratchParser.parseVolumeHeader(volume, 0, UModelIndex(), volumeIndex) != U_SUCCESS
        || !scratchModel.record(volumeIndex, volumeRecord))
        return false;

    // Only FFS volumes can tell free space from data
    if (volumeRecord.ffsVersion != 2 && volumeRecord.ffsVersion != 3)
        return false;
    return scratchParser.parseVolumeBody(volumeIndex, true) == U_SUCCESS;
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
    bruteForceImageBodies.clear();
    bruteForceImageBodiesTried = 0;
    bruteForceFileFacts.clear();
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
            checkUnmappedProtectedRanges(root);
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
    nameBuiltModules();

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
void FfsParser::reportFirstPassProgress(const UModelIndex & index)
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
    USTATUS result = parseCapsule(buffer, 0, UModelIndex(), index);
    if (result == U_SUCCESS || index.isValid()) {
        return result;
    }
    // Try parsing as some image
    return parseImage(buffer, 0, UModelIndex(), index);
}

USTATUS FfsParser::parseImage(const UByteArray & buffer, const UINT32 localOffset, const UModelIndex & parent,
                              UModelIndex & index)
{
    // Try parsing as Intel image, once the image is in the tree its data can't be parsed as another image
    USTATUS result = parseIntelImage(*this, buffer, localOffset, parent, index);
    if (U_SUCCESS != result && !index.isValid()) {
        // Try parsing as AMD image, then as an ME region or update image, then as generic UEFI image or file
        result = parseAMDImage(*this, buffer, localOffset, parent, index);
        if (U_SUCCESS != result && !index.isValid() && isMeRegionFile(buffer))
            result = parseMeRegion(*this, buffer, localOffset, parent, index);
        if (U_SUCCESS != result && !index.isValid())
            result = parseMeUpdateImage(*this, buffer, localOffset, parent, index);
        if (U_SUCCESS != result && !index.isValid())
            result = parseCpdFile(*this, buffer, localOffset, parent, index);
        if (U_SUCCESS != result && !index.isValid())
            result = parseGenericImage(buffer, localOffset, parent, index);
    }

    return result;
}

USTATUS FfsParser::parseGenericImage(const UByteArray & buffer, const UINT32 localOffset,
                                     const UModelIndex & parent, UModelIndex & index)
{
    // Parse as generic UEFI image
    UString name("UEFI image");

    // Add tree item
    index = model->addItem(localOffset, Types::Image, Subtypes::UefiImage, name, UString(), UString(),
                           UByteArray(), buffer, UByteArray(), Fixed, parent);

    // Parse the image as raw area
    imageState.imageBase = model->base(parent) + localOffset;
    imageState.protectedRegionsBase = imageState.imageBase;
    return parseRawArea(index);
}

// The signature covers the image behind the certificate, and then the monotonic count in front of it. Records are
// about bytes of the image, which a capsule in decompressed data has none of
void FfsParser::addFmpSignatureRecord(const FmpCapsule & fmp, const UModelIndex & payload)
{
    if (fmp.signature == 0 || !model->inImage(payload))
        return;
    const UINT32 payloadBase = model->base(payload);
    const UINT32 countSize = sizeof(UEFI_FMP_AUTHENTICATION::MonotonicCount);
    integrityGroups += 1;
    addIntegrity(payload, IntegrityMechanisms::FmpSignature, fmp.hashAlgorithm, fmp.signature, integrityGroups,
                 payloadBase + (fmp.signedOffset - fmp.payloadOffset),
                 fmp.imageOffset + fmp.imageSize - fmp.signedOffset);
    addIntegrity(payload, IntegrityMechanisms::FmpSignature, fmp.hashAlgorithm, fmp.signature, integrityGroups,
                 payloadBase + (fmp.countOffset - fmp.payloadOffset), countSize);
}

USTATUS FfsParser::parseFmpPayload(const FmpCapsule & fmp, const UModelIndex & capsule)
{
    const UByteArray body = model->body(capsule);
    const UINT32 bodyOffset = model->headerSize(capsule);
    const UINT32 headerSize = fmp.imageOffset - fmp.payloadOffset;
    const UByteArray image = body.mid(headerSize, fmp.imageSize);
    const UINT32 size = headerSize + fmp.imageSize + fmp.vendorCodeSize;
    const UModelIndex payload = model->addItem(
        bodyOffset, Types::FmpPayload, 0, UString("FMP payload"), UString(), fmp.payloadInfo.lines(),
        body.left(headerSize), image, body.mid(headerSize + fmp.imageSize, fmp.vendorCodeSize), Fixed, capsule);
    const UByteArray behind = body.mid(size);
    if (!behind.isEmpty())
        (void)model->addItem(bodyOffset + size, Types::Padding, getPaddingType(behind), UString("Padding"),
                             UString(), UString(), UByteArray(), behind, UByteArray(), Fixed, capsule);
    addFmpSignatureRecord(fmp, payload);
    if (fmp.signature == IntegrityResults::Invalid)
        msgError(CapsuleMessages::FmpSignatureInvalid, UString("PKCS#7 signature of the FMP payload is invalid"),
                 payload);

    UModelIndex imageIndex;
    return parseImage(image, headerSize, payload, imageIndex);
}

USTATUS FfsParser::parseCapsule(const UByteArray & capsule, const UINT32 localOffset, const UModelIndex & parent,
                                UModelIndex & index)
{
    // Check buffer size to be more than or equal to size of EFI_CAPSULE_HEADER
    const ByteReader reader(capsule);
    EFI_CAPSULE_HEADER uefiHeader;
    if (!reader.read(0, uefiHeader)) {
        return U_ITEM_NOT_FOUND;
    }

    // Capsules of a platform's own firmware carry its ESRT GUID, which no list of GUIDs can hold. A header of the
    // UEFI layout that spans the whole file, with no reserved flag bits set, marks one, unless a capsule of
    // another layout with a header of its own starts with that GUID
    const bool uefiLayout = uefiHeader.HeaderSize >= sizeof(EFI_CAPSULE_HEADER)
        && uefiHeader.HeaderSize < uefiHeader.CapsuleImageSize
        && uefiHeader.CapsuleImageSize == (UINT32)capsule.size()
        && (uefiHeader.Flags & EFI_CAPSULE_HEADER_FLAG_RESERVED) == 0
        && !capsule.startsWith(TOSHIBA_CAPSULE_GUID)
        && !capsule.startsWith(APTIO_SIGNED_CAPSULE_GUID)
        && !capsule.startsWith(APTIO_UNSIGNED_CAPSULE_GUID);

    UINT32 capsuleHeaderSize = 0;
    // Check buffer for being normal EFI capsule header
    if (capsule.startsWith(EFI_CAPSULE_GUID)
        || capsule.startsWith(EFI_FMP_CAPSULE_GUID)
        || capsule.startsWith(INTEL_CAPSULE_GUID)
        || capsule.startsWith(LENOVO_CAPSULE_GUID)
        || capsule.startsWith(LENOVO2_CAPSULE_GUID)
        || uefiLayout) {
        // Get info
        const EFI_CAPSULE_HEADER & capsuleHeader = uefiHeader;

        // Check sanity of HeaderSize and CapsuleImageSize values
        if (capsuleHeader.HeaderSize < sizeof(EFI_CAPSULE_HEADER)
            || capsuleHeader.HeaderSize > (UINT32)capsule.size()
            || capsuleHeader.HeaderSize > capsuleHeader.CapsuleImageSize) {
            msgError(CapsuleMessages::UefiHeaderSizeInvalid,
                     usprintf("UEFI capsule header size of %Xh (%u) bytes is invalid", capsuleHeader.HeaderSize,
                              capsuleHeader.HeaderSize));
            return U_INVALID_CAPSULE;
        }
        if (capsuleHeader.CapsuleImageSize > (UINT32)capsule.size()) {
            msgError(CapsuleMessages::UefiImageSizeInvalid,
                     usprintf("UEFI capsule image size of %Xh (%u) bytes is invalid",
                              capsuleHeader.CapsuleImageSize, capsuleHeader.CapsuleImageSize));
            return U_INVALID_CAPSULE;
        }

        capsuleHeaderSize = capsuleHeader.HeaderSize;
        UString name("UEFI capsule");
        UString info = UString("Capsule GUID: ")
            + guidToUString(capsuleHeader.CapsuleGuid, false)
            + usprintf("\nImage size: %Xh (%u)\nFlags: %08Xh", capsuleHeader.CapsuleImageSize - capsuleHeaderSize,
                       capsuleHeader.CapsuleImageSize - capsuleHeaderSize, capsuleHeader.Flags);

        // The list of payloads in a capsule for the firmware management protocol belongs to the header
        FmpCapsule fmp;
        const bool isFmp = capsule.startsWith(EFI_FMP_CAPSULE_GUID);
        if (isFmp) {
            const UByteArray content =
                capsule.mid(capsuleHeaderSize, capsuleHeader.CapsuleImageSize - capsuleHeaderSize);
            readFmpCapsule(content, fmp);
            info += fmp.capsuleInfo.below();
            capsuleHeaderSize += fmp.payloadOffset;
        }
        UByteArray header = capsule.left(capsuleHeaderSize);
        UByteArray body = capsule.mid(capsuleHeaderSize);

        // Add tree item
        index = model->addItem(localOffset, Types::Capsule, Subtypes::UefiCapsule, name, UString(), info, header,
                               body, UByteArray(), Fixed, parent);
        if (isFmp) {
            if (fmp.result == FmpCapsule::Valid)
                return parseFmpPayload(fmp, index);
            if (fmp.result == FmpCapsule::UnsupportedKind)
                msgWarning(CapsuleMessages::FmpKindUnsupported,
                           UString("FMP capsule of an unsupported kind, its headers are parsed as part of the "
                                   "image"),
                           index);
            else
                msgError(CapsuleMessages::FmpPayloadInvalid,
                         UString("Payload of the FMP capsule doesn't fit in it"), index);
        }
    }
    // Check buffer for being Toshiba capsule header
    else if (capsule.startsWith(TOSHIBA_CAPSULE_GUID)) {
        // Get info
        TOSHIBA_CAPSULE_HEADER capsuleHeader;
        if (!reader.read(0, capsuleHeader)) {
            return U_INVALID_CAPSULE;
        }

        // Check sanity of HeaderSize and FullSize values
        if (capsuleHeader.HeaderSize < sizeof(TOSHIBA_CAPSULE_HEADER)
            || capsuleHeader.HeaderSize > (UINT32)capsule.size()
            || capsuleHeader.HeaderSize > capsuleHeader.FullSize) {
            msgError(CapsuleMessages::ToshibaHeaderSizeInvalid,
                     usprintf("Toshiba capsule header size of %Xh (%u) bytes is invalid", capsuleHeader.HeaderSize,
                              capsuleHeader.HeaderSize));
            return U_INVALID_CAPSULE;
        }
        if (capsuleHeader.FullSize > (UINT32)capsule.size()) {
            msgError(CapsuleMessages::ToshibaFullSizeInvalid,
                     usprintf("Toshiba capsule full size of %Xh (%u) bytes is invalid", capsuleHeader.FullSize,
                              capsuleHeader.FullSize));
            return U_INVALID_CAPSULE;
        }

        capsuleHeaderSize = capsuleHeader.HeaderSize;
        UByteArray header = capsule.left(capsuleHeaderSize);
        UByteArray body = capsule.mid(capsuleHeaderSize);
        UString name("Toshiba capsule");
        UString info = UString("Capsule GUID: ")
            + guidToUString(capsuleHeader.CapsuleGuid, false)
            + usprintf("\nImage size: %Xh (%u)\nFlags: %08Xh", capsuleHeader.FullSize - capsuleHeaderSize,
                       capsuleHeader.FullSize - capsuleHeaderSize, capsuleHeader.Flags);

        // Add tree item
        index = model->addItem(localOffset, Types::Capsule, Subtypes::ToshibaCapsule, name, UString(), info,
                               header, body, UByteArray(), Fixed, parent);
    }
    // Check buffer for being extended Aptio capsule header
    else if (capsule.startsWith(APTIO_SIGNED_CAPSULE_GUID) || capsule.startsWith(APTIO_UNSIGNED_CAPSULE_GUID)) {
        bool signedCapsule = capsule.startsWith(APTIO_SIGNED_CAPSULE_GUID);

        if ((UINT32)capsule.size() <= sizeof(APTIO_CAPSULE_HEADER)) {
            msgError(CapsuleMessages::AmiTooSmall,
                     UString("AMI capsule image file is smaller than minimum size of 20h (32) bytes"));
            return U_INVALID_CAPSULE;
        }

        // Get info
        APTIO_CAPSULE_HEADER capsuleHeader;
        if (!reader.read(0, capsuleHeader)) {
            return U_INVALID_CAPSULE;
        }

        // Check sanity of RomImageOffset and CapsuleImageSize values
        if (capsuleHeader.RomImageOffset < sizeof(APTIO_CAPSULE_HEADER)
            || capsuleHeader.RomImageOffset > (UINT32)capsule.size()
            || capsuleHeader.RomImageOffset > capsuleHeader.CapsuleHeader.CapsuleImageSize) {
            msgError(CapsuleMessages::AmiImageOffsetInvalid,
                     usprintf("AMI capsule image offset of %Xh (%u) bytes is invalid",
                              capsuleHeader.RomImageOffset, capsuleHeader.RomImageOffset));
            return U_INVALID_CAPSULE;
        }
        if (capsuleHeader.CapsuleHeader.CapsuleImageSize > (UINT32)capsule.size()) {
            msgError(CapsuleMessages::AmiImageSizeInvalid,
                     usprintf("AMI capsule image size of %Xh (%u) bytes is invalid",
                              capsuleHeader.CapsuleHeader.CapsuleImageSize,
                              capsuleHeader.CapsuleHeader.CapsuleImageSize));
            return U_INVALID_CAPSULE;
        }

        capsuleHeaderSize = capsuleHeader.RomImageOffset;
        UByteArray header = capsule.left(capsuleHeaderSize);
        UByteArray body = capsule.mid(capsuleHeaderSize);
        UString name("AMI Aptio capsule");
        UString info = UString("Capsule GUID: ")
            + guidToUString(capsuleHeader.CapsuleHeader.CapsuleGuid, false)
            + usprintf("\nImage size: %Xh (%u)\nFlags: %08Xh",
                       capsuleHeader.CapsuleHeader.CapsuleImageSize - capsuleHeaderSize,
                       capsuleHeader.CapsuleHeader.CapsuleImageSize - capsuleHeaderSize,
                       capsuleHeader.CapsuleHeader.Flags);

        // A UEFI RSA2048/SHA256 certificate follows the header: the key that signs the capsule, then the root key
        // that signs that key, which the firmware trusts. Images that trust the signing key leave the root zero
        UString leakedSigningKey, leakedRootKey;
        const ByteReader headerReader(header);
        WIN_CERTIFICATE_UEFI_GUID certificate;
        EFI_CERT_BLOCK_RSA2048_SHA256 signingKey, rootKey;
        const UINT32 signingKeyOffset = sizeof(APTIO_CAPSULE_HEADER) + sizeof(WIN_CERTIFICATE_UEFI_GUID);
        if (signedCapsule
            && headerReader.read(sizeof(APTIO_CAPSULE_HEADER), certificate)
            && UByteArray(reinterpret_cast<const char*>(&certificate.CertType), sizeof(EFI_GUID))
                == EFI_CERT_TYPE_RSA2048_SHA256_GUID
            && headerReader.read(signingKeyOffset, signingKey)) {
            leakedSigningKey = leakedKeyLookup(rsa2048PublicKeyPem(signingKey.PublicKey));
            if (headerReader.read(signingKeyOffset + sizeof(EFI_CERT_BLOCK_RSA2048_SHA256), rootKey))
                leakedRootKey = leakedKeyLookup(rsa2048PublicKeyPem(rootKey.PublicKey));
        }
        if (!leakedSigningKey.isEmpty())
            info += leakedKeyInfo("Signing key is leaked", leakedSigningKey);
        if (!leakedRootKey.isEmpty())
            info += leakedKeyInfo("Root key is leaked", leakedRootKey);

        // The signed image is the end of the body, which can hold more in a file of the whole flash
        const UINT32 imageSize = capsuleHeader.CapsuleHeader.CapsuleImageSize - capsuleHeaderSize;
        const UINT32 imageOffset = (UINT32)body.size() - imageSize;
        AptioSignature signature;
        if (signedCapsule) {
            signature = verifyAptioSignature(header, body.mid(imageOffset, imageSize), imageOffset == 0);
            info += signature.info.below();
        }

        // Add tree item
        index = model->addItem(localOffset, Types::Capsule,
                               signedCapsule ? Subtypes::AptioSignedCapsule : Subtypes::AptioUnsignedCapsule, name,
                               UString(), info, header, body, UByteArray(), Fixed, parent);
        const UINT32 capsuleBase = model->base(index);
        addAptioSignatureFacts(*this, signature, index, capsuleBase,
                               capsuleBase + capsuleHeaderSize + imageOffset);

        // Show message about possible Aptio signature break
        if (signedCapsule) {
            msgInfo(CapsuleMessages::AptioSigned,
                    UString("Aptio capsule signature may become invalid after image modifications"), index);
        }
        if (!leakedSigningKey.isEmpty()) {
            msgWarning(CapsuleMessages::AptioSigningKeyLeaked,
                       UString("Aptio capsule is signed with a leaked key (")
                           + leakedSigningKey
                           + UString("), anyone can sign a modified one"),
                       index);
        }
        if (!leakedRootKey.isEmpty()) {
            msgWarning(CapsuleMessages::AptioRootKeyLeaked,
                       UString("Aptio capsule root key is leaked (")
                           + leakedRootKey
                           + UString("), anyone can sign capsules for firmware that trusts it"),
                       index);
        }
        if (signature.result == IntegrityResults::Invalid)
            msgError(CapsuleMessages::AptioSignatureInvalid, UString("Aptio capsule signature is invalid"), index);
        if (signature.rootResult == IntegrityResults::Invalid)
            msgError(CapsuleMessages::AptioRootSignatureInvalid,
                     UString("Aptio capsule root signature of the signing key is invalid"), index);
        // A failure the parser can't explain, such as a form of the header it doesn't know, isn't an error
        if (signature.result == IntegrityResults::NotVerified)
            msgWarning(CapsuleMessages::AptioSignatureNotVerified,
                       UString("Aptio capsule signature isn't verified, ") + UString(signature.reason), index);
    }

    // Capsule present
    if (capsuleHeaderSize > 0) {
        UModelIndex imageIndex;

        // Try parsing as some image
        return parseImage(capsule.mid(capsuleHeaderSize), capsuleHeaderSize, index, imageIndex);
    }

    return U_ITEM_NOT_FOUND;
}

// The facts of the nearest volume at or above an item, which the files and sections in it follow: FFS version,
// erase polarity and alignment. Files the brute-force search found outside volumes have their run's instead,
// and outside both there are none, and the callers keep their defaults
bool FfsParser::volumeFacts(const UModelIndex & index, VOLUME_RECORD & facts) const
{
    for (UModelIndex current = index; current.isValid(); current = current.parent()) {
        const std::map<const void*, VOLUME_RECORD>::const_iterator found =
            bruteForceFileFacts.find(current.internalPointer());
        if (found != bruteForceFileFacts.end()) {
            facts = found->second;
            return true;
        }
        if (model->type(current) == Types::Volume)
            return model->record(current, facts);
    }
    return false;
}

// A volume can't hold the start of another that runs past its end. When one does and its header is suspect, as its
// length and block map differ or its checksum is wrong, it ends where its block map does, or at the other volume.
// Volumes start on 4 KB boundaries, a signature elsewhere is data that looks like one, and a volume that runs past
// the end of the data would only become padding
static UINT32 volumeSizeBeforeNextVolume(const UByteArray & data, const UINT32 offset, const UINT32 size,
                                         const UINT32 blockMapSize)
{
    const ByteReader reader(data);
    EFI_FIRMWARE_VOLUME_HEADER header;
    if (!reader.read(offset, header)
        || header.HeaderLength < sizeof(header)
        || header.HeaderLength % sizeof(UINT16) != 0
        || (UINT64)offset + header.HeaderLength > (UINT64)data.size())
        return size;
    const UByteArray headerBytes = data.mid(offset, header.HeaderLength);
    if (size == blockMapSize
        && calculateChecksum16(reinterpret_cast<const UINT16*>(headerBytes.constData()), header.HeaderLength) == 0)
        return size;

    const UINT64 end = (UINT64)offset + size;
    EFI_FIRMWARE_VOLUME_HEADER next;
    for (UINT64 at = (UINT64)offset + 0x1000; at < end && reader.read(at, next); at += 0x1000) {
        if (next.Signature != EFI_FV_SIGNATURE
            || (next.Revision != 1 && next.Revision != 2)
            || next.FvLength >= 0xFFFFFFFFUL
            || at + next.FvLength <= end
            || at + next.FvLength > (UINT64)data.size())
            continue;
        const UINT32 nextOffset = (UINT32)(at - offset);
        return blockMapSize >= header.HeaderLength && blockMapSize <= nextOffset ? blockMapSize : nextOffset;
    }
    return size;
}

// Whether nothing ties items of the type to their place in a raw area: the FIT points to some, and the others are
// searched for
static bool isMovableInRawArea(const UINT8 type)
{
    switch (type) {
        case Types::IntelFit:
        case Types::IntelAcm:
        case Types::BootGuardKeyManifest:
        case Types::BootGuardBootPolicy:
        case Types::PlatformBootPolicy:
        case Types::FasrManifest:
        case Types::FspManifest:
        case Types::FspInfoHeader:
        case Types::ImageDescriptor:
        case Types::AmiFirmwareId:
        case Types::BiosId:
        case Types::NsdbStore:
        case Types::DellWlanFirmware:
        case Types::PcdDatabase:          return true;
        default:                       return false;
    }
}

USTATUS FfsParser::parseRawArea(const UModelIndex & index, const UINT32 areaOffset, const UINT32 areaSize)
{
    // Sanity check
    if (!index.isValid())
        return U_INVALID_PARAMETER;
    if (nestedTooDeep(index))
        return U_SUCCESS;
    if (areaOffset == 0 && areaSize == UINT32_MAX && parsePhoenixFlash(*this, index))
        return U_SUCCESS;

    // Get item data, items of a part of the body are at their offset from the start of the item as well
    UByteArray data = model->wholeBody(index).mid(areaOffset, areaSize > (UINT32)INT32_MAX ? -1 : (int)areaSize);
    UINT32 headerSize = model->headerSize(index) + areaOffset;

    // Search for the first item
    RawAreaSearch search(*this, data, index);
    RawAreaItem found;
    USTATUS result = findNextRawAreaItem(search, 0, found);
    if (result) {
        // No need to parse further
        return U_STORES_NOT_FOUND;
    }

    // Set base of protected regions to be the first volume
    if (model->type(index) == Types::Region && model->subtype(index) == Subtypes::BiosRegion) {
        imageState.protectedRegionsBase = (UINT64)model->base(index) + areaOffset + found.offset;
    }

    // Paddings fix the items above them in place, which an area of nothing but NSDB stores, FITs and components a
    // FIT can list doesn't need. Those the FIT does list are fixed once it is parsed
    const std::vector<AncestorState> ancestorStates = saveAncestorStates(index);

    // First item is not at the beginning of this raw area
    if (found.offset > 0) {
        UByteArray padding = data.left(found.offset);
        // Add tree item
        addRawAreaPadding(headerSize, padding, index);
    }

    // Search for and parse all items
    UINT32 itemsEnd = found.offset; // Of the items added so far
    std::vector<SplitPartitionPart> splitPartitions;
    bool onlyMovableItems = true;

    while (!result) {
        const UINT8 itemType = found.type;
        const UINT32 itemOffset = found.offset;
        const UINT32 itemAltSize = found.alternativeSize;
        UINT32 itemSize = found.size;
        onlyMovableItems = onlyMovableItems && isMovableInRawArea(itemType);

        // Padding between items
        if (itemOffset > itemsEnd)
            addRawAreaPadding(headerSize + itemsEnd, data.mid(itemsEnd, itemOffset - itemsEnd), index);

        // A volume whose length runs into the next one must not swallow it
        const UINT32 headerItemSize = itemSize;
        if (itemType == Types::Volume)
            itemSize = volumeSizeBeforeNextVolume(data, itemOffset, itemSize, itemAltSize);

        // Check that item is fully present in input. A volume cut short in its free space is parsed as far as
        // it goes, Intel FIT builds IFWI 2.0 images with the last volume cut like that.
        UINT32 cutSize = 0;
        if ((itemSize > (UINT32)data.size() || itemOffset + itemSize > (UINT32)data.size())
            && itemType == Types::Volume
            && onlyFreeSpaceIsCutOff(data.mid(itemOffset))) {
            cutSize = (UINT32)((UINT64)itemOffset + itemSize - (UINT32)data.size());
            itemSize -= cutSize;
        }
        if (itemSize > (UINT32)data.size() || itemOffset + itemSize > (UINT32)data.size()) {
            // Mark the rest as padding and finish parsing
            UByteArray padding = data.mid(itemOffset);

            // Add tree item
            UModelIndex paddingIndex = addPadding(model, headerSize + itemOffset, padding, index);
            msgError(
                RawAreaMessages::ItemCutShort,
                itemTypeToUString(itemType)
                    + usprintf(" at offset %Xh with size %Xh overlaps the end of data, only %Xh bytes are left",
                               headerSize + itemOffset, itemSize, (UINT32)data.size() - itemOffset),
                paddingIndex);

            itemsEnd = (UINT32)data.size();
            break;
        }

        // Add the items of the data
        if (const RawAreaFormat* format = found.format) {
            const UByteArray block = data.mid(itemOffset, itemSize);
            result = format->parse(*this, block, headerSize + itemOffset, index);
            if (result) {
                addPadding(model, headerSize + itemOffset, block, index);
            }
            else if (format->alignment != 0
                     && (model->base(index) + headerSize + itemOffset - imageState.imageBase) % format->alignment
                         == 0
                     && itemSize % format->alignment != 0) {
                const UINT32 restSize = format->alignment - itemSize % format->alignment;
                const UByteArray rest = data.mid(itemOffset + itemSize, restSize);
                if ((UINT32)rest.size() == restSize && isUniformByte(rest, ERASED_BYTE)) {
                    model->setAlignmentBytes(model->index(model->rowCount(index) - 1, 0, index), rest);
                    itemSize += restSize;
                }
            }
        }
        else if (itemType == Types::Volume) {
            UModelIndex volumeIndex;
            UByteArray volume = data.mid(itemOffset, itemSize);
            result = parseVolumeHeader(volume, headerSize + itemOffset, index, volumeIndex);
            if (result) {
                msgError(RawAreaMessages::VolumeFailed,
                         UString("Volume header parsing failed with error ") + errorCodeToUString(result), index);
                // Parsing failed, need to add the candidate as Padding
                if (!volumeIndex.isValid()) {
                    addPadding(model, headerSize + itemOffset, volume, index);
                }
            }
            else {
                // Show messages, and keep the cut for the builder
                if (cutSize > 0) {
                    msgError(VolumeMessages::CutShortByFreeSpace,
                             usprintf("Volume size stored in header %Xh is cut short by %Xh bytes of free space",
                                      itemSize + cutSize, cutSize),
                             volumeIndex);
                    VOLUME_CUT_RECORD cutRecord = { };
                    cutRecord.cutSize = cutSize;
                    model->addRecord(volumeIndex, cutRecord);
                }
                if (itemSize + cutSize != headerItemSize)
                    msgError(VolumeMessages::OverlapsNextVolume,
                             usprintf("Volume size stored in header %Xh runs into the next volume, taken as %Xh",
                                      headerItemSize, itemSize),
                             volumeIndex);
                else if (itemSize + cutSize != itemAltSize)
                    msgError(
                        VolumeMessages::SizeDiffersFromBlockMap,
                        usprintf("Volume size stored in header %Xh differs from calculated using block map %Xh",
                                 itemSize + cutSize, itemAltSize),
                        volumeIndex);

                // Parse volume body
                parseVolumeBody(volumeIndex);
            }
        }
        else if (itemType == Types::AmdMicrocode) {
            UModelIndex microcodeIndex;
            UByteArray microcode = data.mid(itemOffset, itemSize);
            result = parseAmdMicrocodeHeader(*this, microcode, headerSize + itemOffset, index, microcodeIndex);
            if (result) {
                msgError(RawAreaMessages::AmdMicrocodeFailed,
                         UString("AMD microcode header parsing failed with error ") + errorCodeToUString(result),
                         index);
                // Parsing failed, need to add the candidate as Padding
                if (!microcodeIndex.isValid()) {
                    addPadding(model, headerSize + itemOffset, microcode, index);
                }
            }
        }
        else if (itemType == Types::BpdtStore) {
            UByteArray bpdtStore = data.mid(itemOffset, itemSize);

            // Add tree item
            UModelIndex bpdtIndex =
                model->addItem(headerSize + itemOffset, Types::BpdtStore, 0, UString("BPDT region"), UString(),
                               UString(), UByteArray(), bpdtStore, UByteArray(), Fixed, index);

            // Parse BPDT region
            UModelIndex bpdtPtIndex;
            UString meVersion;
            result = parseBpdtRegion(*this, bpdtStore, 0, 0, bpdtIndex, bpdtPtIndex, meVersion, &splitPartitions);
            if (result) {
                msgError(RawAreaMessages::BpdtStoreFailed,
                         UString("BPDT store parsing failed with error ") + errorCodeToUString(result), index);
            }
        }
        else {
            return U_UNKNOWN_ITEM_TYPE;
        }

        // Go to next item
        if (model->rowCount(index) > 0)
            reportFirstPassProgress(model->index(model->rowCount(index) - 1, 0, index));
        itemsEnd = itemOffset + itemSize;
        result = findNextRawAreaItem(search, itemsEnd, found);
    }

    // Padding at the end of raw area
    if ((UINT32)data.size() > itemsEnd)
        addRawAreaPadding(headerSize + itemsEnd, data.mid(itemsEnd), index);

    if (onlyMovableItems)
        restoreAncestorStates(ancestorStates);
    parseSplitPartitions(*this, splitPartitions);
    return U_SUCCESS;
}

// A signature of the volume covers it from the end of its extended header. Records are about bytes of the image,
// which a volume in decompressed data has none of
void FfsParser::addVolumeSignatureRecord(const UModelIndex & index, const VolumeEntries & entries,
                                         const UINT32 signedOffset, const UINT32 volumeSize)
{
    if (entries.signature == 0 || signedOffset > volumeSize || !model->inImage(index))
        return;
    integrityGroups += 1;
    addIntegrity(index, IntegrityMechanisms::VolumeSignature, entries.hashAlgorithm, entries.signature,
                 integrityGroups, model->base(index) + signedOffset, volumeSize - signedOffset);
}

USTATUS FfsParser::parseVolumeHeader(const UByteArray & volume, const UINT32 localOffset,
                                     const UModelIndex & parent, UModelIndex & index)
{
    // Sanity check
    if (volume.isEmpty())
        return U_INVALID_PARAMETER;

    // Check that there is space for the volume header and the first entry of its block map
    const ByteReader reader(volume);
    EFI_FIRMWARE_VOLUME_HEADER volumeHeader;
    EFI_FV_BLOCK_MAP_ENTRY entry;
    if (!reader.read(0, volumeHeader) || !reader.read(sizeof(EFI_FIRMWARE_VOLUME_HEADER), entry)) {
        msgError(VolumeMessages::SmallerThanHeader,
                 usprintf("Input volume size %Xh (%u) is smaller than volume header size 40h (64)",
                          (UINT32)volume.size(), (UINT32)volume.size()));
        return U_INVALID_VOLUME;
    }

    // Check sanity of HeaderLength value
    if ((UINT32)ALIGN8(volumeHeader.HeaderLength) > (UINT32)volume.size()) {
        msgError(VolumeMessages::HeaderTooBig, UString("Volume header overlaps the end of data"));
        return U_INVALID_VOLUME;
    }
    // Check sanity of ExtHeaderOffset value
    const bool hasExtendedHeader = volumeHeader.Revision > 1 && volumeHeader.ExtHeaderOffset;
    EFI_FIRMWARE_VOLUME_EXT_HEADER extendedHeader;
    if (hasExtendedHeader
        && ((UINT32)ALIGN8(volumeHeader.ExtHeaderOffset + sizeof(EFI_FIRMWARE_VOLUME_EXT_HEADER))
                > (UINT32)volume.size()
            || !reader.read(volumeHeader.ExtHeaderOffset, extendedHeader))) {
        msgError(VolumeMessages::ExtendedHeaderTooBig, UString("Extended volume header overlaps the end of data"));
        return U_INVALID_VOLUME;
    }

    // Calculate volume header size
    UINT32 headerSize;
    EFI_GUID extendedHeaderGuid = { 0, 0, 0, { 0, 0, 0, 0, 0, 0, 0, 0 } };
    if (hasExtendedHeader) {
        headerSize = volumeHeader.ExtHeaderOffset + extendedHeader.ExtHeaderSize;
        extendedHeaderGuid = extendedHeader.FvName;
    }
    else {
        headerSize = volumeHeader.HeaderLength;
    }

    // Extended header end can be unaligned
    headerSize = ALIGN8(headerSize);

    // Check for volume structure to be known
    bool isUnknown = true;
    bool isNvramVolume = false;
    bool isAppleMicrocodeVolume = false;
    UINT8 ffsVersion = 0;

    // HP marks its NVRAM volume with its file system GUID too, and that volume holds a VSS2 store right after the
    // header instead of files
    UByteArray guid = UByteArray(reinterpret_cast<const char*>(&volumeHeader.FileSystemGuid), sizeof(EFI_GUID));
    const UByteArray storeSignature = volume.mid(headerSize, sizeof(EFI_GUID));
    VSS2_VARIABLE_STORE_HEADER storeHeader;
    if (guid == EFI_HP_FILE_SYSTEM_GUID
        && (storeSignature == NVRAM_VSS2_AUTH_VAR_KEY_DATABASE_GUID || storeSignature == NVRAM_VSS2_STORE_GUID)
        && reader.read(headerSize, storeHeader)
        && storeHeader.Format == NVRAM_VSS_VARIABLE_STORE_FORMATTED) {
        isUnknown = false;
        isNvramVolume = true;
    }
    // Check for FFS v2 volume
    else if (std::find(FFSv2Volumes.begin(), FFSv2Volumes.end(), guid) != FFSv2Volumes.end()) {
        isUnknown = false;
        ffsVersion = 2;
    }
    // Check for FFS v3 volume
    else if (std::find(FFSv3Volumes.begin(), FFSv3Volumes.end(), guid) != FFSv3Volumes.end()) {
        isUnknown = false;
        ffsVersion = 3;
    }
    // Check for VSS NVRAM volume
    else if (guid == NVRAM_MAIN_STORE_VOLUME_GUID
             || guid == NVRAM_ADDITIONAL_STORE_VOLUME_GUID
             || guid == NVRAM_SYSTEM_NV_DATA_VOLUME_GUID) {
        isUnknown = false;
        isNvramVolume = true;
    }
    // Check for Apple Microcode volume, which older Apple images mark with a file system GUID of all zeros
    else if (guid == EFI_APPLE_MICROCODE_VOLUME_GUID
             || (guid == ZERO_GUID && isIntelMicrocodeVolume(volume, volumeHeader.HeaderLength))) {
        isUnknown = false;
        isAppleMicrocodeVolume = true;
        headerSize = EFI_APPLE_MICROCODE_VOLUME_HEADER_SIZE;
    }

    // Check volume revision and alignment
    bool msgAlignmentBitsSet = false;
    bool msgUnaligned = false;
    bool msgUnknownRevision = false;
    UINT32 alignment = 0x10000; // Default volume alignment is 64K
    if (volumeHeader.Revision == 1) {
        // Acquire alignment capability bit
        bool alignmentCap = (volumeHeader.Attributes & EFI_FVB_ALIGNMENT_CAP) != 0;
        if (!alignmentCap) {
            if (volumeHeader.Attributes & 0xFFFF0000)
                msgAlignmentBitsSet = true;
        }
        // Do not check for volume alignment on revision 1 volumes
        // No one gives a single damn about setting it correctly
    }
    else if (volumeHeader.Revision == 2) {
        // Acquire alignment
        alignment = (UINT32)(1UL << ((volumeHeader.Attributes & EFI_FVB2_ALIGNMENT) >> 16));
        // Check alignment
        if (!isUnknown
            && !model->compressed(
                parent) // Alignment checks don't really make sense for compressed volumes because they have to be extracted into memory, and by that point it's unlikely that the module doing such extraction will misalign them
            && ((model->base(parent) + localOffset - imageState.imageBase) % alignment)
                != 0) // Explicit "is not zero" here for better code readability
            msgUnaligned = true;
    }
    else {
        msgUnknownRevision = true;
    }

    // Check attributes
    // Determine value of empty byte
    UINT8 emptyByte = volumeHeader.Attributes & EFI_FVB_ERASE_POLARITY ? 0xFF : 0x00;

    // Check for AppleCRC32 and UsedSpace in ZeroVector
    bool hasAppleCrc32 = false;
    UINT32 volumeSize = (UINT32)volume.size();
    UINT32 appleCrc32;
    UINT32 usedSpace;
    memcpy(&appleCrc32, volumeHeader.ZeroVector + 8, sizeof(appleCrc32));
    memcpy(&usedSpace, volumeHeader.ZeroVector + 12, sizeof(usedSpace));
    if (appleCrc32 != 0) {
        // Calculate CRC32 of the volume body
        UINT32 crc =
            (UINT32)crc32(0, reinterpret_cast<const UINT8*>(volume.constData() + volumeHeader.HeaderLength),
                          volumeSize - volumeHeader.HeaderLength);
        if (crc == appleCrc32) {
            hasAppleCrc32 = true;
        }
    }

    // Check header checksum by recalculating it
    bool msgInvalidChecksum = false;

    if (volumeHeader.HeaderLength < sizeof(EFI_FIRMWARE_VOLUME_HEADER)) {
        msgError(VolumeMessages::HeaderLengthTooSmall,
                 usprintf("Input volume header length %04Xh (%hu) is smaller than volume header size",
                          volumeHeader.HeaderLength, volumeHeader.HeaderLength));
        return U_INVALID_VOLUME;
    }
    // The checksum sums the header as 16-bit words, which would leave the last byte of an odd length out
    if (volumeHeader.HeaderLength % sizeof(UINT16) != 0) {
        msgError(VolumeMessages::HeaderLengthOdd,
                 usprintf("Input volume header length %04Xh (%hu) is not a multiple of 2",
                          volumeHeader.HeaderLength, volumeHeader.HeaderLength));
        return U_INVALID_VOLUME;
    }
    UByteArray tempHeader = volume.left(volumeHeader.HeaderLength);
    reinterpret_cast<EFI_FIRMWARE_VOLUME_HEADER*>(tempHeader.data())->Checksum = 0;
    UINT16 calculated =
        calculateChecksum16(reinterpret_cast<const UINT16*>(tempHeader.constData()), volumeHeader.HeaderLength);
    if (volumeHeader.Checksum != calculated)
        msgInvalidChecksum = true;

    // Get info. A volume can hold nothing but its header, which names an area that has no files yet
    if (headerSize > (UINT32)volume.size()) {
        return U_INVALID_VOLUME;
    }
    UByteArray header = volume.left(headerSize);
    UByteArray body = volume.mid(headerSize);
    UString name = guidToUString(volumeHeader.FileSystemGuid);
    const UINT8* zeroVector = volumeHeader.ZeroVector;
    UString info =
        usprintf("Zero vector:\n%02X %02X %02X %02X %02X %02X %02X %02X\n"
                 "%02X %02X %02X %02X %02X %02X %02X %02X\nFile system GUID: ",
                 zeroVector[0], zeroVector[1], zeroVector[2], zeroVector[3], zeroVector[4], zeroVector[5],
                 zeroVector[6], zeroVector[7], zeroVector[8], zeroVector[9], zeroVector[10], zeroVector[11],
                 zeroVector[12], zeroVector[13], zeroVector[14], zeroVector[15])
        + guidToUString(volumeHeader.FileSystemGuid, false)
        + usprintf("\nRevision: %u\nAttributes: %08Xh\nErase polarity: %u\nChecksum: %04Xh", volumeHeader.Revision,
                   volumeHeader.Attributes, (emptyByte ? 1 : 0), volumeHeader.Checksum)
        + (msgInvalidChecksum ? usprintf(", invalid, should be %04Xh", calculated) : UString(", valid"));

    // Block size and blocks number
    UString infoNumBlocks = usprintf("Number of blocks: %Xh (%u)", entry.NumBlocks, entry.NumBlocks);
    UString infoLength = usprintf("Length: %Xh (%u)", entry.Length, entry.Length);
    if (entry.NumBlocks == 0) {
        infoNumBlocks += UString(", invalid, can not be zero");
    }
    if (entry.Length == 0) {
        infoLength += UString(", invalid, can not be zero");
    }
    if (entry.NumBlocks != 0 && entry.Length != 0) {
        UINT32 volumeAltSize = entry.NumBlocks * entry.Length;
        if (volumeSize != volumeAltSize) {
            if (volumeAltSize % entry.Length == 0 && volumeSize % entry.Length == 0) {
                infoNumBlocks += usprintf(", invalid, should be %Xh", volumeSize / entry.Length);
                infoLength += ", valid";
            }
            else if (volumeAltSize % entry.NumBlocks == 0 && volumeSize % entry.NumBlocks == 0) {
                infoNumBlocks += ", valid";
                infoLength += usprintf(", invalid, should be %Xh", volumeSize / entry.NumBlocks);
            }
        }
        else {
            infoNumBlocks += ", valid";
            infoLength += ", valid";
        }
    }
    info += "\n" + infoNumBlocks + "\n" + infoLength;

    // Extended header
    VolumeEntries entries = { };
    UINT32 signedOffset = 0;
    if (hasExtendedHeader) {
        info += usprintf("\nExtended header size: %Xh (%u)\nVolume GUID: ", extendedHeader.ExtHeaderSize,
                         extendedHeader.ExtHeaderSize)
            + guidToUString(extendedHeader.FvName, false);
        name = guidToUString(extendedHeader.FvName); // Replace FFS GUID with volume GUID
        ItemInfo entriesInfo;
        signedOffset = volumeHeader.ExtHeaderOffset + extendedHeader.ExtHeaderSize;
        entries = readVolumeEntries(volume, volumeHeader.ExtHeaderOffset + (UINT32)sizeof(extendedHeader),
                                    signedOffset, verifiedVolumes < MAX_VERIFIED_VOLUMES, entriesInfo);
        info += entriesInfo.below();
        if (entries.signatureChecked)
            verifiedVolumes += 1;
    }

    // Add text
    UString text = entries.name;
    if (hasAppleCrc32)
        text = UString("AppleCRC32");

    // Add tree item
    UINT8 subtype = Subtypes::UnknownVolume;
    if (!isUnknown) {
        if (ffsVersion == 2)
            subtype = Subtypes::Ffs2Volume;
        else if (ffsVersion == 3)
            subtype = Subtypes::Ffs3Volume;
        else if (isNvramVolume)
            subtype = Subtypes::NvramVolume;
        else if (isAppleMicrocodeVolume)
            subtype = Subtypes::AppleMicrocodeVolume;
    }
    index = model->addItem(localOffset, Types::Volume, subtype, name, text, info, header, body, UByteArray(),
                           Movable, parent);

    // Add the record of the created volume
    VOLUME_RECORD volumeRecord = { };
    volumeRecord.emptyByte = emptyByte;
    volumeRecord.ffsVersion = ffsVersion;
    volumeRecord.hasExtendedHeader = hasExtendedHeader ? TRUE : FALSE;
    volumeRecord.extendedHeaderGuid = extendedHeaderGuid;
    volumeRecord.alignment = alignment;
    volumeRecord.revision = volumeHeader.Revision;
    volumeRecord.hasAppleCrc32 = hasAppleCrc32;
    volumeRecord.usedSpace = usedSpace;
    volumeRecord.isWeakAligned =
        (volumeHeader.Revision > 1 && (volumeHeader.Attributes & EFI_FVB2_WEAK_ALIGNMENT));
    model->addRecord(index, volumeRecord);
    addVolumeSignatureRecord(index, entries, signedOffset, volumeSize);

    // Show messages
    if (isUnknown)
        msgWarning(VolumeMessages::FileSystemUnknown,
                   UString("Unknown file system ") + guidToUString(volumeHeader.FileSystemGuid), index);
    if (entries.invalidOffset != 0)
        msgError(VolumeMessages::EntrySizeInvalid,
                 usprintf("Entry of the extended volume header at %Xh has an invalid size", entries.invalidOffset),
                 index);
    if (entries.signature == IntegrityResults::Invalid)
        msgError(VolumeMessages::SignatureInvalid, UString("RSA signature of the volume is invalid"), index);
    if (msgInvalidChecksum)
        msgError(VolumeMessages::HeaderChecksumInvalid, UString("Volume header checksum is invalid"), index);
    if (msgAlignmentBitsSet)
        msgWarning(VolumeMessages::AlignmentWithoutCapability,
                   UString("Alignment bits set on volume without alignment capability"), index);
    if (msgUnaligned)
        msgWarning(VolumeMessages::Unaligned, UString("Unaligned volume"), index);
    if (msgUnknownRevision)
        msgWarning(VolumeMessages::RevisionUnknown, usprintf("Unknown volume revision %u", volumeHeader.Revision),
                   index);

    return U_SUCCESS;
}

// No parser looks for tables in the code and data of an executable, but for those known to lie there. They become
// items between paddings with the rest of the executable. The map has their offsets and sizes
void FfsParser::splitExecutable(const UModelIndex & index, const std::map<UINT32, UINT32> & tables)
{
    const UINT32 headerSize = model->headerSize(index);
    const UByteArray body = model->wholeBody(index);
    UINT32 end = 0;
    for (std::map<UINT32, UINT32>::const_iterator i = tables.begin(); i != tables.end(); ++i) {
        // A FIT inside of a BIOS info table, or the other way around, is none
        if (i->first < end)
            continue;
        if (i->first > end)
            addPadding(model, headerSize + end, body.mid(end, i->first - end), index);
        const UByteArray table = body.mid(i->first, i->second);
        RawAreaSearch search(*this, table, index);
        if (intelFitSize(search, 0) != 0)
            (void)parseIntelFit(*this, table, headerSize + i->first, index);
        else
            parseBiosInfoTable(*this, table, headerSize + i->first, index);
        end = i->first + i->second;
    }
    if (end < (UINT32)body.size())
        addPadding(model, headerSize + end, body.mid(end), index);
}

// A module with a BIOS info table can have the FIT next to it
void FfsParser::splitExecutableAtBiosInfo(const UModelIndex & index)
{
    if (!nonPiParsing || model->rowCount(index) != 0)
        return;
    const UByteArray body = model->wholeBody(index);
    std::map<UINT32, UINT32> tables;
    UINT32 size = 0;
    for (UINT32 offset = 0; findBiosInfoTable(body, offset, size); offset += size)
        tables[offset] = size;
    if (tables.empty())
        return;

    const UINT64 fitSignatureValue = INTEL_FIT_SIGNATURE;
    const UByteArray fitSignature(reinterpret_cast<const char*>(&fitSignatureValue), sizeof(fitSignatureValue));
    RawAreaSearch search(*this, body, index);
    for (int offset = (int)body.indexOf(fitSignature); offset >= 0;
         offset = (int)body.indexOf(fitSignature, offset + 1)) {
        size = intelFitSize(search, (UINT32)offset);
        if (size != 0)
            tables[(UINT32)offset] = size;
    }
    splitExecutable(index, tables);
}

// Some vendors keep the FIT in the data of an executable without a BIOS info table. The FIT pointer leads there
void FfsParser::splitExecutableAtFit()
{
    const UINT64 fitBase = (UINT64)imageState.fitPointer - imageState.addressDiff;
    if (!nonPiParsing || imageState.fitPointer < imageState.addressDiff || fitBase >= (UINT64)openedImage.size())
        return;
    const UModelIndex index = model->findByBase((UINT32)fitBase);
    const bool executable = model->type(index) == Types::ExecutableImage
        || (model->type(index) == Types::Section
            && (model->subtype(index) == EFI_SECTION_PE32 || model->subtype(index) == EFI_SECTION_TE));
    const UINT32 headerSize = model->headerSize(index);
    if (!executable || model->rowCount(index) != 0 || fitBase < (UINT64)model->base(index) + headerSize)
        return;

    const UINT32 offset = (UINT32)fitBase - model->base(index) - headerSize;
    const UByteArray body = model->body(index);
    RawAreaSearch search(*this, body, index);
    const UINT32 size = intelFitSize(search, offset);
    if (size == 0)
        return;
    std::map<UINT32, UINT32> tables;
    tables[offset] = size;
    splitExecutable(index, tables);
}

// Whether the next file starts right at the end of the one before, where the bytes up to the aligned place should
// be blank. Some old volumes are built like that. A file at the aligned place comes first, and the size of a file
// whose own header is wrong tells nothing
static bool nextFileIsUnaligned(const UByteArray & volumeBody, const UINT32 fileOffset, const UINT32 fileEnd,
                                const UINT8 emptyByte)
{
    const UINT32 aligned = ALIGN8(fileEnd);
    const ByteReader reader(volumeBody);
    EFI_FFS_FILE_HEADER header;
    return aligned != fileEnd
        && !isUniformByte(volumeBody.mid(fileEnd, aligned - fileEnd), emptyByte)
        && readValidFileHeader(reader, fileOffset, header)
        && readValidFileHeader(reader, fileEnd, header)
        && !readValidFileHeader(reader, aligned, header);
}

// Finds the next item at the start or behind it
USTATUS FfsParser::findNextRawAreaItem(RawAreaSearch & search, const UINT32 start, RawAreaItem & item)
{
    const UByteArray & data = search.data;
    const ByteReader & reader = search.reader;
    const UINT32 dataSize = (UINT32)data.size();

    if (dataSize < sizeof(UINT32))
        return U_STORES_NOT_FOUND;

    item = RawAreaItem();
    // UEFIFind's default mode parses UEFI PI and what leads to it, so it looks only for the formats that hold
    // volumes, besides volumes and the BPDT stores of IFWI images
    const RawAreaFormats & formats = nonPiParsing ? rawAreaFormats : volumeContainerFormats;
    UINT32 offset = start;
    for (; offset < dataSize - sizeof(UINT32); offset++) {
        // The formats with a folder of their own go in front of the ones below
        if (formats.find(search, start, offset, item)
            || (nonPiParsing && looseNvramFormats.find(search, start, offset, item)))
            break;
        UINT32 signature = 0;
        (void)reader.read(offset, signature);
        UINT32 restSize = dataSize - offset;
        if (signature == EFI_FV_SIGNATURE) {
            // The signature is inside the header, so the volume must not start before the search start
            if (offset < start + EFI_FV_SIGNATURE_OFFSET)
                continue;

            // The smallest volume header holds one block map entry and the zero entry that ends the map
            const UINT32 volumeOffset = offset - EFI_FV_SIGNATURE_OFFSET;
            EFI_FIRMWARE_VOLUME_HEADER volumeHeader;
            if (dataSize - volumeOffset < sizeof(EFI_FIRMWARE_VOLUME_HEADER) + 2 * sizeof(EFI_FV_BLOCK_MAP_ENTRY)
                || !reader.read(volumeOffset, volumeHeader)) {
                continue;
            }
            if (volumeHeader.FvLength < sizeof(EFI_FIRMWARE_VOLUME_HEADER) + 2 * sizeof(EFI_FV_BLOCK_MAP_ENTRY)
                || volumeHeader.FvLength >= 0xFFFFFFFFUL) {
                continue;
            }
            if (volumeHeader.Revision != 1 && volumeHeader.Revision != 2) {
                continue;
            }

            // Calculate alternative volume size using its BlockMap, which must end before the data does
            item.alternativeSize = 0;
            UINT64 entryOffset = (UINT64)volumeOffset + sizeof(EFI_FIRMWARE_VOLUME_HEADER);
            EFI_FV_BLOCK_MAP_ENTRY entry;
            bool blockMapEnds = false;
            while (reader.read(entryOffset, entry)) {
                if (entry.NumBlocks == 0 || entry.Length == 0) {
                    blockMapEnds = true;
                    break;
                }
                item.alternativeSize += entry.NumBlocks * entry.Length;
                entryOffset += sizeof(EFI_FV_BLOCK_MAP_ENTRY);
            }
            if (!blockMapEnds) {
                continue;
            }

            // All checks passed, volume found
            item.type = Types::Volume;
            item.size = (UINT32)volumeHeader.FvLength;
            item.offset = volumeOffset;
            break;
        }
        else if (signature == BPDT_GREEN_SIGNATURE || signature == BPDT_YELLOW_SIGNATURE) {
            const UINT32 bpdtSize = bpdtStoreSize(search, offset);
            if (bpdtSize == 0)
                continue;

            // All checks passed, BPDT found
            item.type = Types::BpdtStore;
            item.size = bpdtSize;
            item.alternativeSize = bpdtSize;
            item.offset = offset;
            break;
        }

        // Since the AMD microcode header lacks a clear signature, we attempt to parse it as a last resort. Its
        // loader ID, which amdMicrocodeHeaderValid() checks too, rules out most offsets before anything else.
        // UEFIFind's default mode doesn't look for it, as it holds no volumes
        else if (nonPiParsing) {
            const UINT32 tagSize = amdMicrocodeTagSize(reader, offset);
            const UINT64 headerOffset = (UINT64)offset + tagSize;
            UINT16 loaderId = 0;
            AMD_MICROCODE_HEADER ucodeHeader;
            if (!reader.read(headerOffset + offsetof(AMD_MICROCODE_HEADER, LoaderID), loaderId)
                || (loaderId >> 8) != 0x80
                || !reader.read(headerOffset, ucodeHeader)
                || FALSE == amdMicrocodeHeaderValid(&ucodeHeader)) {
                continue;
            }

            UINT32 microcodeLen = amdMicrocodeGetSize(&ucodeHeader);
            // A microcode can't be smaller than its own header, parseAmdMicrocodeHeader() would reject it anyway
            if (microcodeLen < sizeof(AMD_MICROCODE_HEADER) || restSize < (UINT64)tagSize + microcodeLen) {
                continue;
            }

            item.type = Types::AmdMicrocode;
            item.size = tagSize + microcodeLen;
            item.alternativeSize = item.size;
            item.offset = offset;
            break;
        }
    }

    // No more stores found
    if (offset >= dataSize - sizeof(UINT32)) {
        return U_STORES_NOT_FOUND;
    }

    return U_SUCCESS;
}

USTATUS FfsParser::parseVolumeNonUefiData(const UByteArray & data, const UINT32 localOffset,
                                          const UModelIndex & index)
{
    // Sanity check
    if (!index.isValid())
        return U_INVALID_PARAMETER;

    // Data of a known format at the end of a volume need no padding around them. HP's signature can stand in front
    // of such data
    RawAreaSearch search(*this, data, index);
    search.placeOnly = true;
    RawAreaItem item;
    if (findNextRawAreaItem(search, 0, item) == U_SUCCESS
        && item.format
        && (item.offset == 0 || item.offset == HP_VERSION_SIGNATURE_SIZE))
        return parseRawArea(index, localOffset - model->headerSize(index), (UINT32)data.size());

    // Add padding tree item
    UModelIndex paddingIndex =
        model->addItem(localOffset, Types::Padding, Subtypes::DataPadding, UString("Non-UEFI data"), UString(),
                       UString(), UByteArray(), data, UByteArray(), Fixed, index);
    msgWarning(VolumeMessages::NonUefiDataInFreeSpace, UString("Non-UEFI data found in volume free space"),
               paddingIndex);

    // Parse contents as raw area
    return parseRawArea(paddingIndex);
}

// The size of an encrypted volume in the body of a file, or 0 when there is none. The signature behind the data is
// two numbers, each with a type, a size and at most 33 bytes, in a sequence that has a type and a size too
static UINT32 encryptedDataSize(const ByteReader & reader, const UINT64 offset)
{
    const UINT32 overhead = sizeof(ENCRYPTED_DATA_HEADER) + ENCRYPTED_DATA_SIGNATURE_SIZE;
    ENCRYPTED_DATA_HEADER header;
    std::vector<UINT8> signature;
    if (!reader.read(offset, header)
        || header.Signature != ENCRYPTED_DATA_SIGNATURE
        || header.TotalSize <= overhead
        || (header.TotalSize - overhead) % ENCRYPTED_DATA_BLOCK_SIZE != 0
        || !reader.readArray(offset + header.TotalSize - ENCRYPTED_DATA_SIGNATURE_SIZE,
                             ENCRYPTED_DATA_SIGNATURE_SIZE, signature))
        return 0;
    const UINT32 second = 4 + signature[3];
    if (signature[0] != 0x30
        || signature[2] != 0x02
        || signature[3] > 33
        || signature[second] != 0x02
        || signature[1] != 2 + signature[3] + 2 + signature[second + 1]
        || signature[1] > ENCRYPTED_DATA_SIGNATURE_SIZE - 2)
        return 0;
    return header.TotalSize;
}

USTATUS FfsParser::parseVolumeBody(const UModelIndex & index, const bool probe)
{
    // Sanity check
    if (!index.isValid()) {
        return U_INVALID_PARAMETER;
    }
    if (!probe && nestedTooDeep(index)) {
        return U_SUCCESS;
    }

    // Get volume header size and body
    UByteArray volumeBody = model->body(index);
    UINT32 volumeHeaderSize = model->headerSize(index);

    // Parse NVRAM volume with a dedicated function
    if (model->subtype(index) == Subtypes::NvramVolume) {
        return nvramParser->parseNvramVolumeBody(index);
    }

    // Parse Microcode volume with a dedicated function. Microcode isn't UEFI PI, so UEFIFind's default mode leaves
    // the body whole
    if (model->subtype(index) == Subtypes::AppleMicrocodeVolume) {
        if (nonPiParsing)
            parseIntelMicrocodeVolume(*this, index);
        return U_SUCCESS;
    }

    // Get required values from the volume's record
    UINT8 emptyByte = 0xFF;
    UINT8 ffsVersion = 2;
    UINT32 usedSpace = 0;
    UINT8 revision = 2;
    VOLUME_RECORD volumeRecord;
    if (model->record(index, volumeRecord)) {
        emptyByte = volumeRecord.emptyByte;
        ffsVersion = volumeRecord.ffsVersion;
        usedSpace = volumeRecord.usedSpace;
        revision = volumeRecord.revision;
    }

    // Check for unknown FFS version
    if (ffsVersion != 2 && ffsVersion != 3) {
        msgWarning(VolumeMessages::FfsVersionUnknown, usprintf("Unknown FFS version %d", ffsVersion), index);
        return U_SUCCESS;
    }

    // Search for and parse all files
    UINT32 volumeBodySize = (UINT32)volumeBody.size();
    UINT32 fileOffset = 0;
    bool unalignedFiles = false;

    while (fileOffset < volumeBodySize) {
        UINT32 fileSize = getFileSize(volumeBody, fileOffset, ffsVersion, revision);

        // Check that we are at the empty space
        UByteArray header = volumeBody.mid(
            fileOffset, (int)std::min(sizeof(EFI_FFS_FILE_HEADER), (size_t)volumeBodySize - fileOffset));
        if (isUniformByte(header, emptyByte)) { // Empty space
            // Check volume usedSpace entry to be valid
            if (!probe && usedSpace > 0 && usedSpace == fileOffset + volumeHeaderSize) {
                VOLUME_USED_SPACE_RECORD usedSpaceRecord = { };
                usedSpaceRecord.usedSpace = usedSpace;
                model->addRecord(index, usedSpaceRecord);
                const UString text = model->text(index);
                model->setText(index, text.isEmpty() ? UString("UsedSpace") : text + " UsedSpace");
            }

            // Check free space to be actually free
            UByteArray freeSpace = volumeBody.mid(fileOffset);
            if (!isUniformByte(freeSpace, emptyByte)) {
                // Search for the first non-empty byte
                UINT32 i;
                UINT32 size = (UINT32)freeSpace.size();
                const UINT8* current = reinterpret_cast<const UINT8*>(freeSpace.constData());
                for (i = 0; i < size; i++) {
                    if (*current++ != emptyByte) {
                        break; // Exit from parsing loop
                    }
                }

                // Align found index to file alignment
                // It must be possible because minimum 16 bytes of empty were found before
                if (i != ALIGN8(i)) {
                    i = ALIGN8(i) - 8;
                }

                // Add all bytes before as free space
                if (i > 0) {
                    if (probe)
                        return U_STORES_NOT_FOUND;
                    UByteArray free = freeSpace.left(i);

                    // Add free space item
                    model->addItem(volumeHeaderSize + fileOffset, Types::FreeSpace, 0,
                                   UString("Volume free space"), UString(), UString(), UByteArray(), free,
                                   UByteArray(), Movable, index);
                }

                // Parse non-UEFI data
                parseVolumeNonUefiData(freeSpace.mid(i), volumeHeaderSize + fileOffset + i, index);
            }
            else {
                // Add free space item
                model->addItem(volumeHeaderSize + fileOffset, Types::FreeSpace, 0, UString("Volume free space"),
                               UString(), UString(), UByteArray(), freeSpace, UByteArray(), Movable, index);
            }

            break; // Exit from parsing loop
        }

        // A size that can't even hold a file header means there is no file here, so the rest is non-UEFI data
        if (fileSize < sizeof(EFI_FFS_FILE_HEADER)) {
            if (probe)
                return U_STORES_NOT_FOUND;
            // A volume can hold a vendor's table in place of files
            RawAreaSearch search(*this, volumeBody, index);
            RawAreaItem item;
            if (!rawAreaFormats.startAt(search, fileOffset, item))
                msgError(FileMessages::SizeInvalid, UString("File header parsing failed with invalid size"),
                         index);
            parseVolumeNonUefiData(volumeBody.mid(fileOffset), volumeHeaderSize + fileOffset, index);
            break; // Exit from parsing loop
        }

        // We aren't at the end of empty space
        // Check that the remaining space can still have a file in it
        if (volumeBodySize - fileOffset
                < sizeof(EFI_FFS_FILE_HEADER) // Remaining space is smaller than the smallest possible file
            || volumeBodySize - fileOffset < fileSize) { // Remaining space is smaller than non-empty file size
            if (probe)
                return U_STORES_NOT_FOUND;
            // Parse non-UEFI data
            parseVolumeNonUefiData(volumeBody.mid(fileOffset), volumeHeaderSize + fileOffset, index);

            break; // Exit from parsing loop
        }

        // Parse current file's header
        const UINT32 shortBy = phoenixHashFileShortBy(volumeBody, fileOffset, fileSize);
        fileSize += shortBy;
        const UINT32 encryptedSize =
            encryptedDataSize(ByteReader(volumeBody), (UINT64)fileOffset + sizeof(EFI_FFS_FILE_HEADER));
        if (encryptedSize > 0)
            fileSize = std::max(fileSize, (UINT32)sizeof(EFI_FFS_FILE_HEADER) + encryptedSize);
        UModelIndex fileIndex;
        USTATUS result =
            parseFileHeader(volumeBody.mid(fileOffset, fileSize), volumeHeaderSize + fileOffset, index, fileIndex);
        if (!probe && shortBy > 0) {
            msgWarning(
                PhoenixMessages::HashFileSizeDiffers,
                usprintf("Phoenix protected ranges hash file states the size of its table, %Xh, as its own, "
                         "which is %Xh",
                         fileSize - shortBy, fileSize),
                fileIndex.isValid() ? fileIndex : index);
        }
        if (result) {
            if (probe)
                return U_STORES_NOT_FOUND;
            msgError(FileMessages::HeaderFailed,
                     UString("File header parsing failed with error ") + errorCodeToUString(result), index);
            // Keep the bytes of a file that failed to parse in the tree, and continue after it as before
            if (!fileIndex.isValid()) {
                fileIndex = model->addItem(volumeHeaderSize + fileOffset, Types::Padding, Subtypes::DataPadding,
                                           UString("Non-UEFI data"), UString(), UString(), UByteArray(),
                                           volumeBody.mid(fileOffset, fileSize), UByteArray(), Fixed, index);
            }
        }

        // Move to next file
        fileOffset += fileSize;
        if (nextFileIsUnaligned(volumeBody, fileOffset - fileSize, fileOffset, emptyByte)) {
            if (!probe && !unalignedFiles)
                msgWarning(FileMessages::FilesNotAligned,
                           UString("Files follow each other without alignment to 8 bytes"), index);
            unalignedFiles = true;
            continue;
        }

        if (!probe) {
            // Check for alignment bytes after the current file
            // Files must be aligned to 8 bytes boundary inside the FFS volume
            // The alignment byte should be equal to 0xFF (erasePolarity = 1) or 0x00 (erasePolarity = 0)
            UINT32 numAlignmentBytes = ALIGN8(fileOffset) - fileOffset;

            // We might be at the very end of the volume, need a check for it
            if (volumeBodySize < fileOffset + numAlignmentBytes) {
                numAlignmentBytes = volumeBodySize - fileOffset;
            }

            if (numAlignmentBytes > 0) {
                UByteArray alignmentBytes = volumeBody.mid(fileOffset, numAlignmentBytes);
                // Check alignment bytes to be sane
                if (!isUniformByte(alignmentBytes, emptyByte)) {
                    msgWarning(FileMessages::AlignmentBytesUnexpected,
                               usprintf("Unexpected bytes found in file alignment area, should all be %s",
                                        emptyByte ? "FFh" : "00h"),
                               fileIndex);
                    addPin(fileIndex, PinReasons::NotUnderstood, NotUnderstoodCauses::AlignmentBytes);

                    // Add unexpected alignment bytes to tree item info
                    UString info;
                    for (UINT32 i = 0; i < numAlignmentBytes; i++) {
                        info += usprintf(i ? " %02X" : "%02X", (UINT8)alignmentBytes.at(i));
                    }
                    model->addInfoLine(fileIndex, UString("Alignment bytes: ") + info);
                }

                // Store alignment bytes for upholding parsing pre/post-conditions (aka "every byte is accounted for")
                model->setAlignmentBytes(fileIndex, alignmentBytes);
            }
        }

        // Adjust fileOffset
        fileOffset = ALIGN8(fileOffset);
    }

    // Check for duplicate GUIDs: report a file once if an earlier file that isn't a pad file has its GUID.
    // The GUIDs seen so far are kept in a set, as comparing every pair of files is quadratic, and
    // a volume can hold thousands of small files
    std::set<EFI_GUID, OperatorLessForGuids> seenGuids;
    std::map<EFI_GUID, UINT32, OperatorLessForGuids> padFileGuidCounts;
    std::vector<EFI_GUID> padFileGuids; // in the order each first appears
    for (int i = 0; i < model->rowCount(index); i++) {
        UModelIndex current = index.model()->index(i, 0, index);

        // Skip non-file entries
        if (model->type(current) != Types::File) {
            continue;
        }

        const UByteArray fileHeader = model->header(current);
        EFI_GUID guid;
        if (!ByteReader(fileHeader).read(0, guid))
            continue;
        if (seenGuids.count(guid) > 0) {
            msgWarning(FileMessages::DuplicateGuid, UString("File with duplicate GUID ") + guidToUString(guid),
                       current);
        }

        // Pad files usually share one GUID, so they are checked against earlier files, but not remembered
        if (model->subtype(current) != EFI_FV_FILETYPE_PAD) {
            seenGuids.insert(guid);
        }
        else if (padFileGuidCounts[guid]++ == 0) {
            padFileGuids.push_back(guid);
        }
    }

    // Keep the GUIDs the pad files use, as a pad file written anew must take its volume's one
    for (size_t i = 0; i < padFileGuids.size() && !probe; i++) {
        PAD_FILE_GUID_RECORD padFileGuidRecord = { };
        padFileGuidRecord.guid = padFileGuids[i];
        padFileGuidRecord.count = padFileGuidCounts[padFileGuids[i]];
        if (i == MAX_PAD_FILE_GUID_RECORDS || !model->addRecord(index, padFileGuidRecord)) {
            msgWarning(FileMessages::TooManyPadFileGuids,
                       UString("Too many pad file GUIDs to keep, the rest are left out"), index);
            break;
        }
    }

    // Parse bodies
    for (int i = 0; i < model->rowCount(index); i++) {
        UModelIndex current = index.model()->index(i, 0, index);

        switch (model->type(current)) {
            case Types::File:    parseFileBody(current); break;
            case Types::Padding:
            case Types::FreeSpace:
                // No parsing required
                break;
            default: return U_UNKNOWN_ITEM_TYPE;
        }
        reportFirstPassProgress(current);
    }

    return U_SUCCESS;
}

UINT32 FfsParser::getFileSize(const UByteArray & volume, const UINT32 fileOffset, const UINT8 ffsVersion,
                              const UINT8 revision)
{
    const ByteReader reader(volume);
    EFI_FFS_FILE_HEADER fileHeader;
    if (!reader.read(fileOffset, fileHeader)) {
        return 0;
    }

    if (ffsVersion == 2) {
        UINT32 size = uint24ToUint32(fileHeader.Size);
        // Special case of Lenovo large file insize FFSv2 Rev2 volume
        if (revision == 2 && (fileHeader.Attributes & FFS_ATTRIB_LARGE_FILE)) {
            EFI_FFS_FILE_HEADER2_LENOVO fileHeader2Lenovo;
            if (!reader.read(fileOffset, fileHeader2Lenovo)) {
                return 0;
            }
            return (UINT32)fileHeader2Lenovo.ExtendedSize;
        }

        return size;
    }
    else if (ffsVersion == 3) {
        if (fileHeader.Attributes & FFS_ATTRIB_LARGE_FILE) {
            EFI_FFS_FILE_HEADER2 fileHeader2;
            if (!reader.read(fileOffset, fileHeader2)) {
                return 0;
            }
            return (UINT32)fileHeader2.ExtendedSize;
        }

        return uint24ToUint32(fileHeader.Size);
    }

    return 0;
}

USTATUS FfsParser::parseFileHeader(const UByteArray & file, const UINT32 localOffset, const UModelIndex & parent,
                                   UModelIndex & index)
{
    // Sanity check
    if (file.isEmpty()) {
        return U_INVALID_PARAMETER;
    }
    EFI_FFS_FILE_HEADER fileHeader;
    if (!ByteReader(file).read(0, fileHeader)) {
        return U_INVALID_FILE;
    }

    // Obtain required information from parent volume
    UINT8 ffsVersion = 2;
    bool isWeakAligned = false;
    UINT32 volumeAlignment = 0xFFFFFFFF;
    UINT8 volumeRevision = 2;
    VOLUME_RECORD volumeRecord;
    if (volumeFacts(parent, volumeRecord)) {
        ffsVersion = volumeRecord.ffsVersion;
        volumeAlignment = volumeRecord.alignment;
        volumeRevision = volumeRecord.revision;
        isWeakAligned = volumeRecord.isWeakAligned;
    }

    // Get file header
    UByteArray header = file.left(sizeof(EFI_FFS_FILE_HEADER));
    if (fileHeader.Attributes & FFS_ATTRIB_LARGE_FILE) {
        if (ffsVersion == 2 && volumeRevision == 2) {
            if ((UINT32)file.size() < sizeof(EFI_FFS_FILE_HEADER2_LENOVO))
                return U_INVALID_FILE;
            header = file.left(sizeof(EFI_FFS_FILE_HEADER2_LENOVO));
        }
        if (ffsVersion == 3) {
            if ((UINT32)file.size() < sizeof(EFI_FFS_FILE_HEADER2))
                return U_INVALID_FILE;
            header = file.left(sizeof(EFI_FFS_FILE_HEADER2));
        }
    }

    // Check file alignment
    bool msgUnalignedFile = false;
    UINT8 alignmentPower = ffsAlignmentTable[(fileHeader.Attributes & FFS_ATTRIB_DATA_ALIGNMENT) >> 3];
    if (volumeRevision > 1 && (fileHeader.Attributes & FFS_ATTRIB_DATA_ALIGNMENT2)) {
        alignmentPower = ffsAlignment2Table[(fileHeader.Attributes & FFS_ATTRIB_DATA_ALIGNMENT) >> 3];
    }

    UINT32 alignment = (UINT32)(1UL << alignmentPower);
    if ((localOffset + header.size()) % alignment) {
        msgUnalignedFile = true;
    }

    // Check file alignment against volume alignment
    bool msgFileAlignmentIsGreaterThanVolumeAlignment = false;
    if (!isWeakAligned && volumeAlignment < alignment) {
        msgFileAlignmentIsGreaterThanVolumeAlignment = true;
    }

    // Get file body
    UByteArray body;
    // Zero-body-sized files are OK per UEFI PI spec
    if (file.size() > header.size()) {
        body = file.mid(header.size());
    }

    // Check for file tail presence
    UByteArray tail;
    bool msgInvalidTailValue = false;
    UINT16 tailValue = 0;
    bool msgTailedFileTooSmall = false;
    if (volumeRevision == 1 && (fileHeader.Attributes & FFS_ATTRIB_TAIL_PRESENT)) {
        // Check if the file actually has at least 2 bytes of body
        if ((UINT32)body.size() < sizeof(UINT16)) {
            msgTailedFileTooSmall = true;
        }
        else {
            // Get tail and remove it from file body
            tail = body.right(sizeof(UINT16));
            body = body.left(body.size() - sizeof(UINT16));

            // Check file tail
            if (ByteReader(tail).read(0, tailValue)
                && fileHeader.IntegrityCheck.TailReference != (UINT16)~tailValue)
                msgInvalidTailValue = true;
        }
    }

    // Check header checksum
    UINT8 calculatedHeader = 0x100
        - (calculateSum8(reinterpret_cast<const UINT8*>(header.constData()), (UINT32)header.size())
           - fileHeader.IntegrityCheck.Checksum.Header
           - fileHeader.IntegrityCheck.Checksum.File
           - fileHeader.State);
    bool msgInvalidHeaderChecksum = false;
    if (fileHeader.IntegrityCheck.Checksum.Header != calculatedHeader) {
        msgInvalidHeaderChecksum = true;
    }

    // Check data checksum
    // Data checksum must be calculated
    bool msgInvalidDataChecksum = false;
    bool msgDataChecksumForEmptyFile = false;
    UINT8 calculatedData = 0;
    if (fileHeader.Attributes & FFS_ATTRIB_CHECKSUM) {
        if (body.size() == 0)
            msgDataChecksumForEmptyFile = true;
        else
            calculatedData =
                calculateChecksum8(reinterpret_cast<const UINT8*>(body.constData()), (UINT32)body.size());
    }
    // Data checksum must be one of predefined values
    else if (volumeRevision == 1) {
        calculatedData = FFS_FIXED_CHECKSUM;
    }
    else {
        calculatedData = FFS_FIXED_CHECKSUM2;
    }

    if (body.size() > 0 && fileHeader.IntegrityCheck.Checksum.File != calculatedData) {
        msgInvalidDataChecksum = true;
    }

    // Check file type
    bool msgUnknownType = false;
    if (fileHeader.Type > EFI_FV_FILETYPE_MM_CORE_STANDALONE && fileHeader.Type != EFI_FV_FILETYPE_PAD) {
        msgUnknownType = true;
    };

    // Get info
    UString name;
    if (fileHeader.Type != EFI_FV_FILETYPE_PAD) {
        name = guidToUString(fileHeader.Name);
    }
    else {
        name = UString("Padding file");
    }

    UString info = UString("File GUID: ")
        + guidToUString(fileHeader.Name, false)
        + usprintf("\nType: %02Xh\nAttributes: %02Xh\nState: %02Xh", fileHeader.Type, fileHeader.Attributes,
                   fileHeader.State)
        + usprintf("\nHeader checksum: %02Xh", fileHeader.IntegrityCheck.Checksum.Header)
        + (msgInvalidHeaderChecksum ? usprintf(", invalid, should be %02Xh", calculatedHeader)
                                    : UString(", valid"))
        + usprintf("\nData checksum: %02Xh", fileHeader.IntegrityCheck.Checksum.File)
        + (msgInvalidDataChecksum ? usprintf(", invalid, should be %02Xh", calculatedData) : UString(", valid"));

    UString text;
    bool isVtf = false;
    bool isDxeCore = false;
    // Check if the file is a Volume Top File
    UByteArray fileGuid = UByteArray(reinterpret_cast<const char*>(&fileHeader.Name), sizeof(EFI_GUID));
    if (fileGuid == EFI_FFS_VOLUME_TOP_FILE_GUID) {
        // Mark it as the last VTF
        // This information will later be used to determine memory addresses of uncompressed image elements
        // Because the last byte of the last VFT is mapped to 0xFFFFFFFF physical memory address
        isVtf = true;
        text = UString("Volume Top File");
    }
    // Check if the file is the first DXE Core
    else if (fileGuid == EFI_DXE_CORE_GUID || fileGuid == AMI_CORE_DXE_GUID) {
        // Mark is as first DXE core
        // This information may be used to determine DXE volume offset for old AMI or post-IBB protected ranges
        isDxeCore = true;
    }

    // Construct fixed state
    ItemFixedState fixed = (ItemFixedState)((fileHeader.Attributes & FFS_ATTRIB_FIXED) != 0);

    // Add tree item
    index = model->addItem(localOffset, Types::File, fileHeader.Type, name, text, info, header, body, tail, fixed,
                           parent);

    // Add the record of the created file
    FILE_RECORD fileRecord = { };
    fileRecord.emptyByte = (fileHeader.State & EFI_FILE_ERASE_POLARITY) ? 0xFF : 0x00;
    fileRecord.guid = fileHeader.Name;
    model->addRecord(index, fileRecord);
    if (fileHeader.Attributes & FFS_ATTRIB_FIXED)
        addPin(index, PinReasons::FfsFixedAttribute);

    // Override lastVtf index, if needed. Only the highest VTF outside of compressed data ends right below 4 GB,
    // where the image is mapped from, and files the PSP loads are parsed before the volumes around them
    const bool keepLastVtf = imageState.lastVtf.isValid()
        && !model->compressed(imageState.lastVtf)
        && (model->compressed(index) || model->base(index) < model->base(imageState.lastVtf));
    if (isVtf && !keepLastVtf) {
        imageState.lastVtf = index;
    }

    // Override first DXE core index, if needed
    if (isDxeCore && !imageState.dxeCore.isValid()) {
        imageState.dxeCore = index;
    }

    // Show messages
    if (msgUnalignedFile)
        msgWarning(FileMessages::Unaligned, UString("Unaligned file"), index);
    if (msgFileAlignmentIsGreaterThanVolumeAlignment)
        msgWarning(
            FileMessages::AlignmentAboveVolume,
            usprintf("File alignment %Xh is greater than parent volume alignment %Xh", alignment, volumeAlignment),
            index);
    if (msgInvalidHeaderChecksum)
        msgError(FileMessages::HeaderChecksumInvalid,
                 usprintf("Invalid file header checksum %02Xh, should be %02Xh",
                          fileHeader.IntegrityCheck.Checksum.Header, calculatedHeader),
                 index);
    if (msgInvalidDataChecksum)
        msgError(FileMessages::DataChecksumInvalid,
                 usprintf("Invalid file data checksum %02Xh, should be %02Xh",
                          fileHeader.IntegrityCheck.Checksum.File, calculatedData),
                 index);
    if (msgInvalidTailValue)
        msgError(FileMessages::TailInvalid, usprintf("Invalid file tail value %04Xh", tailValue), index);
    if (msgUnknownType)
        msgWarning(FileMessages::TypeUnknown, usprintf("Unknown file type %02Xh", fileHeader.Type), index);
    if (msgTailedFileTooSmall)
        msgError(FileMessages::TooSmallForTail, UString("File with a tail is too small"), index);
    if (msgDataChecksumForEmptyFile)
        msgError(FileMessages::EmptyWithDataChecksum, UString("Data checksum attribute set for empty file"),
                 index);

    return U_SUCCESS;
}

UINT32 FfsParser::getSectionSize(const UByteArray & file, const UINT32 sectionOffset, const UINT8 ffsVersion)
{
    const ByteReader reader(file);
    EFI_COMMON_SECTION_HEADER sectionHeader;
    if (!reader.read(sectionOffset, sectionHeader)) {
        return 0;
    }

    if (ffsVersion == 2) {
        return uint24ToUint32(sectionHeader.Size);
    }
    else if (ffsVersion == 3) {
        UINT32 size = uint24ToUint32(sectionHeader.Size);
        if (size == EFI_SECTION2_IS_USED) {
            EFI_COMMON_SECTION_HEADER2 sectionHeader2;
            if (!reader.read(sectionOffset, sectionHeader2)) {
                return 0;
            }
            return sectionHeader2.ExtendedSize;
        }

        return size;
    }

    return 0;
}

// A body that starts with an NVAR entry, or is erased, as an NVAR store file holds
static bool nvarStoreOrErased(const UByteArray & body)
{
    UINT32 signature = 0;
    return (ByteReader(body).read(0, signature) && signature == NVRAM_NVAR_ENTRY_SIGNATURE)
        || isUniformByte(body, 0xFF);
}

USTATUS FfsParser::parseFile(const UByteArray & file, const UINT32 localOffset, const UModelIndex & parent)
{
    UModelIndex index;
    const USTATUS result = parseFileHeader(file, localOffset, parent, index);
    if (result != U_SUCCESS)
        return result;
    (void)parseFileBody(index);
    return U_SUCCESS;
}

// AMI keeps data at a fixed place of the flash in a raw file of one of these GUIDs
static bool isAmiRomHoleGuid(const UByteArray & fileGuid)
{
    const UByteArray* const guids[] = {
        &AMI_ROM_HOLE_FILE_GUID_0,  &AMI_ROM_HOLE_FILE_GUID_1,  &AMI_ROM_HOLE_FILE_GUID_2,
        &AMI_ROM_HOLE_FILE_GUID_3,  &AMI_ROM_HOLE_FILE_GUID_4,  &AMI_ROM_HOLE_FILE_GUID_5,
        &AMI_ROM_HOLE_FILE_GUID_6,  &AMI_ROM_HOLE_FILE_GUID_7,  &AMI_ROM_HOLE_FILE_GUID_8,
        &AMI_ROM_HOLE_FILE_GUID_9,  &AMI_ROM_HOLE_FILE_GUID_10, &AMI_ROM_HOLE_FILE_GUID_11,
        &AMI_ROM_HOLE_FILE_GUID_12, &AMI_ROM_HOLE_FILE_GUID_13, &AMI_ROM_HOLE_FILE_GUID_14,
        &AMI_ROM_HOLE_FILE_GUID_15,
    };
    for (size_t i = 0; i < sizeof(guids) / sizeof(guids[0]); i++) {
        if (fileGuid == *guids[i])
            return true;
    }
    return false;
}

USTATUS FfsParser::parseFileBody(const UModelIndex & index)
{
    // Sanity check
    if (!index.isValid())
        return U_INVALID_PARAMETER;

    // Do not parse non-file bodies
    if (model->type(index) != Types::File)
        return U_SUCCESS;

    // Parse padding file body
    if (model->subtype(index) == EFI_FV_FILETYPE_PAD)
        return parsePadFileBody(index);

    // Parse raw files as raw areas
    if (model->subtype(index) == EFI_FV_FILETYPE_RAW || model->subtype(index) == EFI_FV_FILETYPE_ALL) {
        FILE_RECORD fileRecord = { };
        (void)model->record(index, fileRecord);
        const UByteArray fileGuid(reinterpret_cast<const char*>(&fileRecord.guid), sizeof(EFI_GUID));

        // Parse AMI ROM hole. The data the hole is kept for can be a volume or other known items, so UEFIFind's
        // default mode, which parses UEFI PI and what leads to it, parses it too
        if (isAmiRomHoleGuid(fileGuid)) {
            model->setText(index, UString("AMI ROM hole"));
            // Mark ROM hole file as Fixed in the image
            model->setFixed(index, Fixed);
            addPin(index, PinReasons::RomHole);
            return parseRawArea(index);
        }

        // The other files named by their GUID hold nothing that leads to UEFI PI, so UEFIFind's default mode
        // leaves them whole
        if (nonPiParsing) {
            // Parse NVAR store. A file of its GUID holding something else, such as a DVAR store after erased
            // bytes, is parsed as other raw files
            if (fileGuid == NVRAM_NVAR_STORE_FILE_GUID && nvarStoreOrErased(model->body(index))) {
                model->setText(index, UString("NVAR store"));
                return parseNvarStore(index);
            }
            if (fileGuid == NVRAM_NVAR_PEI_EXTERNAL_DEFAULTS_FILE_GUID) {
                model->setText(index, UString("NVRAM external defaults"));
                return parseNvarStore(index);
            }
            if (fileGuid == NVRAM_NVAR_BB_DEFAULTS_FILE_GUID) {
                model->setText(index, UString("NVAR BB defaults"));
                return parseNvarStore(index);
            }
            // Parse vendor hash file
            if (fileGuid == PHOENIX_HASH_FILE_GUID) {
                return parsePhoenixHashFile(*this, index);
            }
            if (fileGuid == PHOENIX_CMOS_MAP_FILE_GUID && parsePhoenixCmosMap(*this, index) == U_SUCCESS) {
                return U_SUCCESS;
            }
            // Parse HP ROM layout table, a file of its GUID without the table's signature is parsed as other raw
            // files
            if (fileGuid == HP_ROM_LAYOUT_FILE_GUID && parseHpRomLayoutFile(*this, index) == U_SUCCESS) {
                return U_SUCCESS;
            }
        }

        // Brute-force mode tries the body as an image once the normal parse is done, which it keeps
        if (bruteForce)
            bruteForceImageBodies.push_back(index);
        if (parseSections(model->body(index), index, true) != U_SUCCESS) {
            // UEFIFind's default mode searches the body for volumes only, which it then looks for
            if (!nonPiParsing)
                return parseRawArea(index);
            // Without sections, a raw file holds the same data a raw section can: vendors put PE images,
            // NVAR stores and ACPI tables into raw files without a section around them
            if (parseAmiNvar(*this, index, true) == U_SUCCESS) {
                model->setText(index, UString("NVAR store"));
                return U_SUCCESS;
            }
            if (parsePeImageSectionBody(index, true) == U_SUCCESS) {
                model->setText(index, UString("PE32 image"));
                return U_SUCCESS;
            }
            if (parseTeImageSectionBody(index, true) == U_SUCCESS) {
                model->setText(index, UString("TE image"));
                return U_SUCCESS;
            }
            if (parseAcpiTableBody(index) == U_SUCCESS)
                return U_SUCCESS;
            return parseRawArea(index);
        }
    }

    // An encrypted volume is all there is to show of a file that holds one
    const UByteArray body = model->body(index);
    const UINT32 encryptedSize = encryptedDataSize(ByteReader(body), 0);
    if (encryptedSize != 0 && encryptedSize == (UINT32)body.size()) {
        const UINT32 dataSize =
            encryptedSize - (UINT32)sizeof(ENCRYPTED_DATA_HEADER) - ENCRYPTED_DATA_SIGNATURE_SIZE;
        model->setText(index, UString("Encrypted data"));
        model->addInfo(
            index,
            usprintf("\nEncrypted data size: %Xh (%u)\nEncrypted data signature: ECDSA", dataSize, dataSize));
        const UByteArray header = model->header(index);
        EFI_FFS_FILE_HEADER fileHeader;
        (void)ByteReader(header).read(0, fileHeader);
        const UINT32 statedSize = uint24ToUint32(fileHeader.Size);
        if (header.size() == sizeof(fileHeader) && statedSize != sizeof(fileHeader) + encryptedSize)
            model->addInfo(index, usprintf("\nSize in the file header: %Xh (%u)", statedSize, statedSize));
        return U_SUCCESS;
    }

    // Parse sections
    return parseSections(body, index);
}

// Data of the startup code that some firmware puts into a padding file, with nothing behind it
struct PAD_FILE_DATA {
    UINT32 size;
    const char* name;
    UString info;
};

// Finds out if the data of a padding file, which ends distance bytes before the end of its volume, is such data
static bool isStartupCodeData(const UByteArray & data, const UINT64 distance, const UINT8 emptyByte,
                              PAD_FILE_DATA & found)
{
    const ByteReader reader(data);
    UINT64 address = 0;
    if (!reader.read(0, address))
        return false;
    if (address == RESET_VECTOR_ADDRESS) {
        found.size = sizeof(address);
        found.name = "Reset vector address";
        found.info = usprintf("Address: %08Xh", (UINT32)address);
    }
    else {
        UINT8 jump = 0;
        if (distance + (UINT64)data.size() != TOP_SWAP_STARTUP_BLOCK_SIZE + TOP_SWAP_STARTUP_CODE_SIZE
            || !reader.read(TOP_SWAP_STARTUP_CODE_JUMP_OFFSET, jump)
            || (jump != 0xE9 && jump != 0xEB)
            || !reader.fits(0, TOP_SWAP_STARTUP_CODE_SIZE)
            || data.left(TOP_SWAP_STARTUP_CODE_SIZE)
                    .indexOf(UByteArray(TOP_SWAP_STARTUP_CODE_PROTECTED_MODE,
                                        TOP_SWAP_STARTUP_CODE_PROTECTED_MODE_SIZE))
                < 0)
            return false;
        found.size = TOP_SWAP_STARTUP_CODE_SIZE;
        found.name = "Top swap startup code";
        found.info =
            usprintf("Top swap block size: %Xh (%u)", TOP_SWAP_STARTUP_BLOCK_SIZE, TOP_SWAP_STARTUP_BLOCK_SIZE);
    }
    return isUniformByte(data.mid(found.size), emptyByte);
}

USTATUS FfsParser::parsePadFileBody(const UModelIndex & index)
{
    // Sanity check
    if (!index.isValid())
        return U_INVALID_PARAMETER;

    UByteArray body = model->body(index);

    // Check if all bytes of the file are empty, by the erase polarity of the volume it is in
    UINT8 emptyByte = 0xFF;
    VOLUME_RECORD volumeRecord;
    if (volumeFacts(index, volumeRecord))
        emptyByte = volumeRecord.emptyByte;

    // Check if the whole padding file is empty
    if (isUniformByte(body, emptyByte))
        return U_SUCCESS;

    // Search for the first non-empty byte
    UINT32 nonEmptyByteOffset;
    UINT32 size = (UINT32)body.size();
    const UINT8* current = reinterpret_cast<const UINT8*>(body.constData());
    for (nonEmptyByteOffset = 0; nonEmptyByteOffset < size; nonEmptyByteOffset++) {
        if (*current++ != emptyByte)
            break;
    }

    // Add all bytes before as free space...
    UINT32 headerSize = model->headerSize(index);
    if (nonEmptyByteOffset >= 8) {
        // Align free space to 8 bytes boundary
        if (nonEmptyByteOffset != ALIGN8(nonEmptyByteOffset))
            nonEmptyByteOffset = ALIGN8(nonEmptyByteOffset) - 8;

        UByteArray free = body.left(nonEmptyByteOffset);

        // Add tree item
        model->addItem(headerSize, Types::FreeSpace, 0, UString("Free space"), UString(), UString(), UByteArray(),
                       free, UByteArray(), Movable, index);
    }
    else {
        nonEmptyByteOffset = 0;
    }

    // ... and all bytes after as a padding
    UByteArray padding = body.mid(nonEmptyByteOffset);

    // Check for that data to be recovery startup AP data for x86
    // https://github.com/tianocore/edk2/blob/stable/202011/BaseTools/Source/C/GenFv/GenFvInternalLib.c#L106
    // The data is found as an item of the raw area, as are the FIT and the components it lists behind it.
    // UEFIFind's default mode looks for none of them, so there the data is like any other in a padding file
    if (nonPiParsing && padding.left(STARTUP_AP_DATA_SIZE) == STARTUP_AP_DATA_X86_128K) {
        // Rename the file
        model->setName(index, UString("Startup AP data padding file"));
        return parseRawArea(index, nonEmptyByteOffset);
    }

    const UINT64 fileEnd = (UINT64)model->offset(index) + headerSize + size;
    const UINT64 volumeSize = model->fullSize(model->parent(index));
    PAD_FILE_DATA found;
    if (fileEnd <= volumeSize && isStartupCodeData(padding, volumeSize - fileEnd, emptyByte, found)) {
        model->setName(index, UString(found.name) + UString(" padding file"));
        const UINT32 dataOffset = headerSize + nonEmptyByteOffset;
        model->addItem(dataOffset, Types::Padding, Subtypes::DataPadding, UString(found.name), UString(),
                       found.info, UByteArray(), padding.left(found.size), UByteArray(), Fixed, index);
        if ((UINT32)padding.size() > found.size)
            model->addItem(dataOffset + found.size, Types::FreeSpace, 0, UString("Free space"), UString(),
                           UString(), UByteArray(), padding.mid(found.size), UByteArray(), Movable, index);
        return U_SUCCESS;
    }
    else { // Not a data array
        // Add tree item
        UModelIndex dataIndex = model->addItem(headerSize + nonEmptyByteOffset, Types::Padding,
                                               Subtypes::DataPadding, UString("Non-UEFI data"), UString(),
                                               UString(), UByteArray(), padding, UByteArray(), Fixed, index);

        // Show message
        msgWarning(FileMessages::NonUefiDataInPadFile, UString("Non-UEFI data found in padding file"), dataIndex);

        // Rename the file
        model->setName(index, UString("Non-empty padding file"));

        // Parse contents as raw area, some vendors keep microcode updates and other items in padding files
        (void)parseRawArea(dataIndex);
        return U_SUCCESS;
    }

    return U_SUCCESS;
}

USTATUS FfsParser::parseSections(const UByteArray & sections, const UModelIndex & index, const bool probe,
                                 const UINT32 areaOffset)
{
    // Sanity check
    if (!index.isValid())
        return U_INVALID_PARAMETER;
    if (!probe && nestedTooDeep(index))
        return U_SUCCESS;

    // Search for and parse all sections. They may be in a part of the body only, which a brute-force search found,
    // and are at their offset from the start of the item then too
    UINT32 fileBodySize = (UINT32)sections.size();
    UINT32 fileHeaderSize = model->headerSize(index) + areaOffset;
    UINT32 sectionOffset = 0;
    const int firstRow = model->rowCount(index);
    USTATUS result = U_SUCCESS;

    // Obtain required information from parent volume
    UINT8 ffsVersion = 2;
    VOLUME_RECORD volumeRecord;
    if (volumeFacts(index, volumeRecord))
        ffsVersion = volumeRecord.ffsVersion;

    // Iterate over sections. Those of a file in older Phoenix firmware follow each other without alignment
    const bool unaligned = isPhoenixFile(model, index);
    UINT32 sectionSize = 0;
    while (sectionOffset < fileBodySize) {
        // Get section size
        sectionSize = getSectionSize(sections, sectionOffset, ffsVersion);

        // Check section size to be sane
        if (sectionSize < sizeof(EFI_COMMON_SECTION_HEADER) || sectionSize > (fileBodySize - sectionOffset)) {
            // Final parsing
            if (!probe) {
                // Add padding to fill the rest of sections
                UByteArray padding = sections.mid(sectionOffset);

                // Add tree item
                UModelIndex dataIndex =
                    model->addItem(fileHeaderSize + sectionOffset, Types::Padding, Subtypes::DataPadding,
                                   UString("Non-UEFI data"), UString(), UString(), UByteArray(), padding,
                                   UByteArray(), Fixed, index);

                // Show message
                msgWarning(SectionMessages::NonUefiData, UString("Non-UEFI data found in sections area"),
                           dataIndex);

                // Exit from parsing loop
                break;
            }
            // Preliminary parsing
            else {
                return U_INVALID_SECTION;
            }
        }

        // Parse section header
        UModelIndex sectionIndex;
        result = parseSectionHeader(sections.mid(sectionOffset, sectionSize), fileHeaderSize + sectionOffset,
                                    index, sectionIndex, probe);
        if (result) {
            if (probe)
                return U_INVALID_SECTION;
            msgError(SectionMessages::HeaderFailed,
                     UString("Section header parsing failed with error ") + errorCodeToUString(result), index);
            // Keep the bytes of a section that failed to parse in the tree, and continue after it as before
            if (!sectionIndex.isValid()) {
                sectionIndex =
                    model->addItem(fileHeaderSize + sectionOffset, Types::Padding, Subtypes::DataPadding,
                                   UString("Non-UEFI data"), UString(), UString(), UByteArray(),
                                   sections.mid(sectionOffset, sectionSize), UByteArray(), Fixed, index);
            }
        }

        // Move to next section
        sectionOffset += sectionSize;
        if (unaligned)
            continue;

        if (!probe) {
            // Check for alignment bytes after the current section
            // Sections must be aligned to 4 bytes boundary inside the FFS file
            // The alignment byte should be equal to 0x00 regardless of erasePolarity
            UINT32 numAlignmentBytes = ALIGN4(sectionOffset) - sectionOffset;

            // We might be at the very end of the file, need a check for it
            if (fileBodySize < sectionOffset + numAlignmentBytes) {
                numAlignmentBytes = fileBodySize - sectionOffset;
            }

            if (numAlignmentBytes > 0) {
                UByteArray alignmentBytes = sections.mid(sectionOffset, numAlignmentBytes);
                // Check alignment bytes to be sane
                if (!isUniformByte(alignmentBytes, 0x00)) {
                    msgWarning(SectionMessages::AlignmentBytesUnexpected,
                               UString("Unexpected bytes found in section alignment area, should all be 00h"),
                               sectionIndex);
                    addPin(sectionIndex, PinReasons::NotUnderstood, NotUnderstoodCauses::AlignmentBytes);

                    // Add unexpected alignment bytes to tree item info
                    UString info;
                    for (UINT32 i = 0; i < numAlignmentBytes; i++) {
                        info += usprintf(i ? " %02X" : "%02X", (UINT8)alignmentBytes.at(i));
                    }
                    model->addInfoLine(sectionIndex, UString("Alignment bytes: ") + info);
                }

                // Store alignment bytes for upholding parsing pre/post-conditions (aka "every byte is accounted for")
                model->setAlignmentBytes(sectionIndex, alignmentBytes);
            }
        }

        // Adjust sectionOffset
        sectionOffset = ALIGN4(sectionOffset);
    }

    // Bytes after the last section up to a 4-byte boundary are kept as its alignment bytes. Encapsulated data
    // often pads its last section that way, while files seldom do, and both kinds share a volume, so a record
    // keeps the choice of each parent for the builder instead of one rule per volume
    // Only a padding that reaches a 4-byte boundary at the end of the container shows that choice
    if (!probe
        && !unaligned
        && areaOffset == 0
        && sectionOffset == fileBodySize
        && model->rowCount(index) > firstRow) {
        const UModelIndex lastIndex = model->index(model->rowCount(index) - 1, 0, index);
        if (model->type(lastIndex) == Types::Section && !model->hasEmptyAlignmentBytes(lastIndex)) {
            LAST_SECTION_PADDING_RECORD paddingRecord = { };
            paddingRecord.alignment = 4;
            model->addRecord(index, paddingRecord);
        }
    }

    // Parse bodies, will be skipped if probing
    for (int i = firstRow; i < model->rowCount(index); i++) {
        UModelIndex current = index.model()->index(i, 0, index);

        switch (model->type(current)) {
            case Types::Section: parseSectionBody(current); break;
            case Types::Padding:
                // No parsing required
                break;
            default: return U_UNKNOWN_ITEM_TYPE;
        }
    }

    return U_SUCCESS;
}

USTATUS FfsParser::parseSectionHeader(const UByteArray & section, const UINT32 localOffset,
                                      const UModelIndex & parent, UModelIndex & index, const bool probe)
{
    // Check sanity
    EFI_COMMON_SECTION_HEADER sectionHeader;
    if (!ByteReader(section).read(0, sectionHeader)) {
        return U_INVALID_SECTION;
    }

    // No section has type 00h, but a size at the start of other data reads as the header of one
    if (probe && sectionHeader.Type == EFI_SECTION_ALL)
        return U_INVALID_SECTION;

    switch (sectionHeader.Type) {
        // Special
        case EFI_SECTION_COMPRESSION:
            return parseCompressedSectionHeader(section, localOffset, parent, index, probe);
        case EFI_SECTION_GUID_DEFINED: return parseGuidedSectionHeader(section, localOffset, parent, index, probe);
        case EFI_SECTION_FREEFORM_SUBTYPE_GUID:
            return parseFreeformGuidedSectionHeader(section, localOffset, parent, index, probe);
        case EFI_SECTION_VERSION: return parseVersionSectionHeader(section, localOffset, parent, index, probe);
        case PHOENIX_SECTION_POSTCODE:
        case INSYDE_SECTION_POSTCODE:
            return parsePostcodeSectionHeader(section, localOffset, parent, index, probe);
        case PHOENIX_SECTION_CODE_REFERENCE:
            return parsePhoenixCodeReference(*this, section, localOffset, parent, index, probe);
        // Common
        case EFI_SECTION_DISPOSABLE:
        case EFI_SECTION_DXE_DEPEX:
        case EFI_SECTION_PEI_DEPEX:
        case EFI_SECTION_MM_DEPEX:
        case EFI_SECTION_PE32:
        case EFI_SECTION_PIC:
        case EFI_SECTION_TE:
        case PHOENIX_SECTION_PE32:
        case EFI_SECTION_COMPATIBILITY16:
        case EFI_SECTION_USER_INTERFACE:
        case EFI_SECTION_FIRMWARE_VOLUME_IMAGE:
        case EFI_SECTION_RAW: return parseCommonSectionHeader(section, localOffset, parent, index, probe);
        // Unknown
        default:
            USTATUS result = parseCommonSectionHeader(section, localOffset, parent, index, probe);
            const bool phoenixType = sectionHeader.Type == PHOENIX_SECTION_UNKNOWN_C6
                || sectionHeader.Type == PHOENIX_SECTION_UNKNOWN_D1;
            if (!probe && !(phoenixType && isPhoenixFile(model, parent)))
                msgWarning(SectionMessages::TypeUnknown,
                           usprintf("Section with unknown type %02Xh", sectionHeader.Type), index);
            return result;
    }
}

USTATUS FfsParser::parseCommonSectionHeader(const UByteArray & section, const UINT32 localOffset,
                                            const UModelIndex & parent, UModelIndex & index, const bool probe)
{
    // Check sanity
    EFI_COMMON_SECTION_HEADER sectionHeader;
    if (!ByteReader(section).read(0, sectionHeader)) {
        return U_INVALID_SECTION;
    }

    // Obtain required information from parent volume
    UINT8 ffsVersion = 2;
    VOLUME_RECORD volumeRecord;
    if (volumeFacts(parent, volumeRecord))
        ffsVersion = volumeRecord.ffsVersion;

    // Obtain header fields
    UINT32 headerSize = sizeof(EFI_COMMON_SECTION_HEADER);
    if (ffsVersion == 3 && uint24ToUint32(sectionHeader.Size) == EFI_SECTION2_IS_USED)
        headerSize = sizeof(EFI_COMMON_SECTION_HEADER2);
    UINT8 type = sectionHeader.Type;

    // Check sanity again
    if ((UINT32)section.size() < headerSize) {
        return U_INVALID_SECTION;
    }

    UByteArray header = section.left(headerSize);
    UByteArray body = section.mid(headerSize);

    // Get info
    UString name = sectionTypeToUString(type) + UString(" section");
    UString info = usprintf("Type: %02Xh", type);

    // Add tree item
    if (!probe) {
        index = model->addItem(localOffset, Types::Section, type, name, UString(), info, header, body,
                               UByteArray(), Movable, parent);
    }

    return U_SUCCESS;
}

USTATUS FfsParser::parseCompressedSectionHeader(const UByteArray & section, const UINT32 localOffset,
                                                const UModelIndex & parent, UModelIndex & index, const bool probe)
{
    // Check sanity
    const ByteReader reader(section);
    EFI_COMMON_SECTION_HEADER sectionHeader;
    if (!reader.read(0, sectionHeader))
        return U_INVALID_SECTION;

    // Obtain required information from parent volume
    UINT8 ffsVersion = 2;
    VOLUME_RECORD volumeRecord;
    if (volumeFacts(parent, volumeRecord))
        ffsVersion = volumeRecord.ffsVersion;

    // Obtain header fields, which follow a longer common header in a section with an extended size
    UINT32 commonHeaderSize = sizeof(EFI_COMMON_SECTION_HEADER);
    if (ffsVersion == 3 && uint24ToUint32(sectionHeader.Size) == EFI_SECTION2_IS_USED)
        commonHeaderSize = sizeof(EFI_COMMON_SECTION_HEADER2);
    EFI_COMPRESSION_SECTION compressedSectionHeader;
    UINT32 headerSize = commonHeaderSize + sizeof(EFI_COMPRESSION_SECTION);
    UINT64 sectionEnd = section.size();
    if (isPhoenixFile(model, parent)) {
        // Older Phoenix firmware has the compressed stream right here, which states both sizes. It can keep some
        // room behind it, such as for another logo
        TIANO_STREAM_HEADER streamHeader;
        if (!reader.read(commonHeaderSize, streamHeader))
            return U_INVALID_SECTION;
        compressedSectionHeader.CompressionType = EFI_STANDARD_COMPRESSION;
        compressedSectionHeader.UncompressedLength = streamHeader.UnpackedSize;
        headerSize = commonHeaderSize;
        sectionEnd = std::min(sectionEnd, (UINT64)headerSize + sizeof(streamHeader) + streamHeader.PackedSize);
    }
    else if (!reader.read(commonHeaderSize, compressedSectionHeader))
        return U_INVALID_SECTION;
    const UINT8 compressionType = compressedSectionHeader.CompressionType;
    const UINT32 uncompressedLength = compressedSectionHeader.UncompressedLength;

    UByteArray header = section.left(headerSize);
    UByteArray body = section.mid(headerSize, (int)(sectionEnd - headerSize));
    UByteArray tail = section.mid((int)sectionEnd);

    // Get info
    UString name = sectionTypeToUString(sectionHeader.Type) + UString(" section");
    UString info = usprintf("Type: %02Xh\nCompression type: %02Xh\nDecompressed size: %Xh (%u)",
                            sectionHeader.Type, compressionType, uncompressedLength, uncompressedLength);

    // Add tree item
    if (!probe) {
        index = model->addItem(localOffset, Types::Section, sectionHeader.Type, name, UString(), info, header,
                               body, tail, Movable, parent);

        // Add the section's record
        COMPRESSED_SECTION_RECORD sectionRecord = { };
        sectionRecord.compressionType = compressionType;
        sectionRecord.uncompressedSize = uncompressedLength;
        model->addRecord(index, sectionRecord);
    }

    return U_SUCCESS;
}

// A section signed with RSA2048/SHA256 keeps a PKCS#1 v1.5 signature with SHA-256 of all that follows the
// certificate, made with the key in the certificate and the exponent 65537. Key and signature are big-endian. A
// section built with room for a signature that was never made keeps erased bytes there
static UString rsa2048Sha256SectionSignature(const EFI_CERT_BLOCK_RSA2048_SHA256 & certificate,
                                             const UByteArray & signedData)
{
    ItemInfo info;
    const UByteArray signature(reinterpret_cast<const char*>(certificate.Signature),
                               sizeof(certificate.Signature));
    const bool erased = signature == UByteArray(sizeof(certificate.Signature), '\x00')
        || signature == UByteArray(sizeof(certificate.Signature), '\xFF');
    if (erased) {
        info.text("Signature", UString("not set"));
        return info.below();
    }
    const UByteArray hashType(reinterpret_cast<const char*>(&certificate.HashType), sizeof(EFI_GUID));
    if (hashType != EFI_HASH_ALGORITHM_SHA256_GUID) {
        info.notVerified("Signature", "its hash isn't SHA-256");
        return info.below();
    }
    if (signedData.isEmpty()) {
        info.notVerified("Signature", "the section holds no data");
        return info.below();
    }
    const rsa_signature_check check =
        rsa_check_signature(certificate.PublicKey, sizeof(certificate.PublicKey), RSA2048_SHA256_SECTION_EXPONENT,
                            certificate.Signature, sizeof(certificate.Signature), TCG_SIGNATURE_SCHEME_ID_RSASSA,
                            TCG_HASH_ALGORITHM_ID_SHA256, reinterpret_cast<const UINT8*>(signedData.constData()),
                            (UINT32)signedData.size());
    if (check == RSA_SIGNATURE_NOT_SUPPORTED)
        info.notVerified("Signature", "the key isn't supported");
    else
        info.result("Signature", check == RSA_SIGNATURE_VALID);
    return info.below();
}

USTATUS FfsParser::parseGuidedSectionHeader(const UByteArray & section, const UINT32 localOffset,
                                            const UModelIndex & parent, UModelIndex & index, const bool probe)
{
    // Check sanity
    const ByteReader reader(section);
    EFI_COMMON_SECTION_HEADER sectionHeader;
    if (!reader.read(0, sectionHeader))
        return U_INVALID_SECTION;

    // Obtain required information from parent volume
    UINT8 ffsVersion = 2;
    VOLUME_RECORD volumeRecord;
    if (volumeFacts(parent, volumeRecord))
        ffsVersion = volumeRecord.ffsVersion;

    // Obtain header fields, which follow a longer common header in a section with an extended size
    UINT32 commonHeaderSize = sizeof(EFI_COMMON_SECTION_HEADER);
    if (ffsVersion == 3 && uint24ToUint32(sectionHeader.Size) == EFI_SECTION2_IS_USED)
        commonHeaderSize = sizeof(EFI_COMMON_SECTION_HEADER2);
    EFI_GUID_DEFINED_SECTION guidDefinedSectionHeader;
    if (!reader.read(commonHeaderSize, guidDefinedSectionHeader))
        return U_INVALID_SECTION;
    const UINT32 headerSize = commonHeaderSize + sizeof(EFI_GUID_DEFINED_SECTION);
    const EFI_GUID guid = guidDefinedSectionHeader.SectionDefinitionGuid;
    UINT32 dataOffset = guidDefinedSectionHeader.DataOffset;
    const UINT16 attributes = guidDefinedSectionHeader.Attributes;

    // Check sanity again
    if ((UINT32)section.size() < dataOffset)
        return U_INVALID_SECTION;

    // Check for special GUIDed sections
    UString additionalInfo;
    UByteArray baGuid(reinterpret_cast<const char*>(&guid), sizeof(EFI_GUID));
    bool msgSignedSectionFound = false;
    bool msgNoAuthStatusAttribute = false;
    bool msgNoProcessingRequiredAttributeCompressed = false;
    bool msgNoProcessingRequiredAttributeSigned = false;
    bool msgUnexpectedSignedDataOffset = false;
    bool msgInvalidCrc = false;
    bool msgUnknownCertType = false;
    bool msgUnknownCertSubtype = false;
    bool msgProcessingRequiredAttributeOnUnknownGuidedSection = false;
    UString leakedKey;
    bool msgInvalidCompressedSize = false;
    if (baGuid == EFI_GUIDED_SECTION_CRC32) {
        if ((attributes & EFI_GUIDED_SECTION_AUTH_STATUS_VALID)
            == 0) { // Check that AuthStatusValid attribute is set on compressed GUIDed sections
            msgNoAuthStatusAttribute = true;
        }

        UINT32 crc = 0;
        if (!reader.read(headerSize, crc))
            return U_INVALID_SECTION;

        additionalInfo += UString("\nChecksum type: CRC32");
        // Calculate CRC32 of section data
        UINT32 calculated = (UINT32)crc32(0, reinterpret_cast<const UINT8*>(section.constData()) + dataOffset,
                                          (uInt)(section.size() - dataOffset));
        if (crc == calculated) {
            additionalInfo += usprintf("\nChecksum: %08Xh, valid", crc);
        }
        else {
            additionalInfo += usprintf("\nChecksum: %08Xh, invalid, should be %08Xh", crc, calculated);
            msgInvalidCrc = true;
        }
        // No need to change dataOffset here
    }
    else if (baGuid == EFI_GUIDED_SECTION_LZMA
             || baGuid == EFI_GUIDED_SECTION_LZMA_HP
             || baGuid == EFI_GUIDED_SECTION_LZMA_MS
             || baGuid == EFI_GUIDED_SECTION_LZMAF86
             || baGuid == EFI_GUIDED_SECTION_TIANO
             || baGuid == EFI_GUIDED_SECTION_GZIP) {
        if ((attributes & EFI_GUIDED_SECTION_PROCESSING_REQUIRED)
            == 0) { // Check that ProcessingRequired attribute is set on compressed GUIDed sections
            msgNoProcessingRequiredAttributeCompressed = true;
        }
        // No need to change dataOffset here
    }
    else if (baGuid == EFI_GUIDED_SECTION_ZLIB_AMD) {
        if ((attributes & EFI_GUIDED_SECTION_PROCESSING_REQUIRED)
            == 0) { // Check that ProcessingRequired attribute is set on compressed GUIDed sections
            msgNoProcessingRequiredAttributeCompressed = true;
        }

        EFI_AMD_ZLIB_SECTION_HEADER amdZlibSectionHeader;
        if (!reader.read(headerSize, amdZlibSectionHeader))
            return U_INVALID_SECTION;

        // Check the compressed size to be sane
        if ((UINT32)section.size()
            != headerSize + sizeof(EFI_AMD_ZLIB_SECTION_HEADER) + amdZlibSectionHeader.CompressedSize) {
            msgInvalidCompressedSize = true;
        }

        // Adjust dataOffset
        dataOffset += sizeof(EFI_AMD_ZLIB_SECTION_HEADER);
    }
    else if (baGuid == EFI_GUIDED_SECTION_BROTLI) {
        if ((attributes & EFI_GUIDED_SECTION_PROCESSING_REQUIRED)
            == 0) { // Check that ProcessingRequired attribute is set on compressed GUIDed sections
            msgNoProcessingRequiredAttributeCompressed = true;
        }

        if ((UINT32)section.size() < headerSize + sizeof(EFI_BROTLI_SECTION_HEADER))
            return U_INVALID_SECTION;

        // Adjust dataOffset
        dataOffset += sizeof(EFI_BROTLI_SECTION_HEADER);
    }
    else if (baGuid == EFI_CERT_TYPE_RSA2048_SHA256_GUID) {
        if ((attributes & EFI_GUIDED_SECTION_PROCESSING_REQUIRED)
            == 0) { // Check that ProcessingRequired attribute is set on signed GUIDed sections
            msgNoProcessingRequiredAttributeSigned = true;
        }

        // Get certificate type and length
        const UINT32 certificateEnd = headerSize + sizeof(EFI_CERT_BLOCK_RSA2048_SHA256);
        if ((UINT32)section.size() < certificateEnd)
            return U_INVALID_SECTION;

        // The data follows the certificate block, where the extraction handler reads it. DataOffset points
        // at the block when ProcessingRequired is set, and past it otherwise, for cores without a handler
        msgUnexpectedSignedDataOffset = (dataOffset != headerSize && dataOffset != certificateEnd);
        dataOffset = certificateEnd;
        additionalInfo += UString("\nCertificate type: RSA2048/SHA256");
        msgSignedSectionFound = true;

        EFI_CERT_BLOCK_RSA2048_SHA256 certificate;
        if (reader.read(headerSize, certificate)) {
            leakedKey = leakedKeyLookup(rsa2048PublicKeyPem(certificate.PublicKey));
            additionalInfo += rsa2048Sha256SectionSignature(certificate, section.mid(certificateEnd));
        }
    }
    else if (baGuid == EFI_FIRMWARE_CONTENTS_SIGNED_GUID) {
        if ((attributes & EFI_GUIDED_SECTION_PROCESSING_REQUIRED)
            == 0) { // Check that ProcessingRequired attribute is set on signed GUIDed sections
            msgNoProcessingRequiredAttributeSigned = true;
        }

        // Get certificate type and length
        WIN_CERTIFICATE winCertificate;
        if (!reader.read(headerSize, winCertificate))
            return U_INVALID_SECTION;
        UINT32 certLength = winCertificate.Length;
        UINT16 certType = winCertificate.CertificateType;

        // The data follows the certificate, which DataOffset points at or past, as in RSA2048/SHA256 sections.
        // The certificate length comes from the image, so the sum is checked in 64 bits
        if ((UINT64)headerSize + certLength > (UINT64)section.size())
            return U_INVALID_SECTION;
        msgUnexpectedSignedDataOffset = (dataOffset != headerSize && dataOffset != headerSize + certLength);
        dataOffset = headerSize + certLength;

        // Check certificate type
        if (certType == WIN_CERT_TYPE_EFI_GUID) {
            additionalInfo += UString("\nCertificate type: UEFI");

            // Get certificate GUID
            WIN_CERTIFICATE_UEFI_GUID winCertificateUefiGuid;
            if (!reader.read(headerSize, winCertificateUefiGuid))
                return U_INVALID_SECTION;
            UByteArray certTypeGuid(reinterpret_cast<const char*>(&winCertificateUefiGuid.CertType),
                                    sizeof(EFI_GUID));

            if (certTypeGuid == EFI_CERT_TYPE_RSA2048_SHA256_GUID) {
                additionalInfo += UString("\nCertificate subtype: RSA2048/SHA256");

                EFI_CERT_BLOCK_RSA2048_SHA256 certificate;
                if (certLength >= sizeof(WIN_CERTIFICATE_UEFI_GUID) + sizeof(EFI_CERT_BLOCK_RSA2048_SHA256)
                    && reader.read(headerSize + sizeof(WIN_CERTIFICATE_UEFI_GUID), certificate))
                    leakedKey = leakedKeyLookup(rsa2048PublicKeyPem(certificate.PublicKey));
            }
            else {
                ItemInfo subtypeInfo;
                subtypeInfo.phrases("Certificate subtype",
                                    UString("unknown, GUID ") + guidToUString(winCertificateUefiGuid.CertType));
                additionalInfo += subtypeInfo.below();
                msgUnknownCertSubtype = true;
            }
        }
        else {
            additionalInfo += usprintf("\nCertificate type: unknown (%04Xh)", certType);
            msgUnknownCertType = true;
        }
        msgSignedSectionFound = true;
    }
    // Check that ProcessingRequired attribute is not set on GUIDed sections with unknown GUID
    else if ((attributes & EFI_GUIDED_SECTION_PROCESSING_REQUIRED) == EFI_GUIDED_SECTION_PROCESSING_REQUIRED) {
        msgProcessingRequiredAttributeOnUnknownGuidedSection = true;
    }
    if (!leakedKey.isEmpty())
        additionalInfo += leakedKeyInfo("Signing key is leaked", leakedKey);

    UByteArray header = section.left(dataOffset);
    UByteArray body = section.mid(dataOffset);

    // Get info
    UString name = guidToUString(guid);
    UString info = UString("Section GUID: ")
        + guidToUString(guid, false)
        + usprintf("\nType: %02Xh\nAttributes: %04Xh", sectionHeader.Type, attributes);

    // Append additional info
    info += additionalInfo;

    // Add tree item
    if (!probe) {
        index = model->addItem(localOffset, Types::Section, sectionHeader.Type, name, UString(), info, header,
                               body, UByteArray(), Movable, parent);

        // Add the section's record
        GUIDED_SECTION_RECORD sectionRecord = { };
        sectionRecord.guid = guid;
        model->addRecord(index, sectionRecord);

        // Show messages
        if (msgSignedSectionFound)
            msgInfo(SectionMessages::GuidedSigned,
                    UString("GUIDed section signature may become invalid after modification"), index);
        if (!leakedKey.isEmpty()) {
            msgWarning(SectionMessages::GuidedKeyLeaked,
                       UString("GUIDed section is signed with a leaked key (")
                           + leakedKey
                           + UString("), anyone can sign a modified one"),
                       index);
        }
        if (msgNoAuthStatusAttribute)
            msgWarning(SectionMessages::Crc32WithoutAuthStatus,
                       UString("CRC32 GUIDed section without AuthStatusValid attribute"), index);
        if (msgNoProcessingRequiredAttributeCompressed)
            msgWarning(SectionMessages::CompressedWithoutProcessing,
                       UString("Compressed GUIDed section without ProcessingRequired attribute"), index);
        if (msgNoProcessingRequiredAttributeSigned)
            msgWarning(SectionMessages::SignedWithoutProcessing,
                       UString("Signed GUIDed section without ProcessingRequired attribute"), index);
        if (msgUnexpectedSignedDataOffset)
            msgError(
                SectionMessages::SignedDataOffsetInvalid,
                usprintf("Signed GUIDed section data offset %Xh points neither to its certificate nor past it",
                         guidDefinedSectionHeader.DataOffset),
                index);
        if (msgInvalidCrc)
            msgError(SectionMessages::Crc32Invalid, UString("CRC32 GUIDed section with invalid checksum"), index);
        if (msgUnknownCertType)
            msgWarning(SectionMessages::CertificateTypeUnknown,
                       UString("Signed GUIDed section with unknown certificate type"), index);
        if (msgUnknownCertSubtype)
            msgWarning(SectionMessages::CertificateSubtypeUnknown,
                       UString("Signed GUIDed section with unknown certificate subtype"), index);
        if (msgProcessingRequiredAttributeOnUnknownGuidedSection)
            msgWarning(SectionMessages::UnknownGuidNeedsProcessing,
                       UString("Processing required bit set for GUIDed section with unknown GUID"), index);
        if (msgInvalidCompressedSize)
            msgError(SectionMessages::AmdZlibSizeInvalid,
                     UString("AMD Zlib-compressed section with invalid compressed size"), index);
    }

    return U_SUCCESS;
}

USTATUS FfsParser::parseFreeformGuidedSectionHeader(const UByteArray & section, const UINT32 localOffset,
                                                    const UModelIndex & parent, UModelIndex & index,
                                                    const bool probe)
{
    // Check sanity
    const ByteReader reader(section);
    EFI_COMMON_SECTION_HEADER sectionHeader;
    if (!reader.read(0, sectionHeader))
        return U_INVALID_SECTION;

    // Obtain required information from parent volume
    UINT8 ffsVersion = 2;
    VOLUME_RECORD volumeRecord;
    if (volumeFacts(parent, volumeRecord))
        ffsVersion = volumeRecord.ffsVersion;

    // Obtain header fields, which follow a longer common header in a section with an extended size
    UINT32 commonHeaderSize = sizeof(EFI_COMMON_SECTION_HEADER);
    if (ffsVersion == 3 && uint24ToUint32(sectionHeader.Size) == EFI_SECTION2_IS_USED)
        commonHeaderSize = sizeof(EFI_COMMON_SECTION_HEADER2);
    EFI_FREEFORM_SUBTYPE_GUID_SECTION fsgSectionHeader;
    if (!reader.read(commonHeaderSize, fsgSectionHeader))
        return U_INVALID_SECTION;
    const UINT32 headerSize = commonHeaderSize + sizeof(EFI_FREEFORM_SUBTYPE_GUID_SECTION);
    const EFI_GUID guid = fsgSectionHeader.SubTypeGuid;
    const UINT8 type = sectionHeader.Type;

    UByteArray header = section.left(headerSize);
    UByteArray body = section.mid(headerSize);

    // Get info
    UString name = sectionTypeToUString(type) + (" section");
    UString info = usprintf("Type: %02Xh\nSubtype GUID: ", type) + guidToUString(guid, false);

    // Add tree item
    if (!probe) {
        index = model->addItem(localOffset, Types::Section, type, name, UString(), info, header, body,
                               UByteArray(), Movable, parent);

        // Add the section's record
        FREEFORM_GUIDED_SECTION_RECORD sectionRecord = { };
        sectionRecord.guid = guid;
        model->addRecord(index, sectionRecord);

        // Rename section
        model->setName(index, guidToUString(guid));
    }

    return U_SUCCESS;
}

USTATUS FfsParser::parseVersionSectionHeader(const UByteArray & section, const UINT32 localOffset,
                                             const UModelIndex & parent, UModelIndex & index, const bool probe)
{
    // Check sanity
    const ByteReader reader(section);
    EFI_COMMON_SECTION_HEADER sectionHeader;
    if (!reader.read(0, sectionHeader))
        return U_INVALID_SECTION;

    // Obtain required information from parent volume
    UINT8 ffsVersion = 2;
    VOLUME_RECORD volumeRecord;
    if (volumeFacts(parent, volumeRecord))
        ffsVersion = volumeRecord.ffsVersion;

    // Obtain header fields, which follow a longer common header in a section with an extended size
    UINT32 commonHeaderSize = sizeof(EFI_COMMON_SECTION_HEADER);
    if (ffsVersion == 3 && uint24ToUint32(sectionHeader.Size) == EFI_SECTION2_IS_USED)
        commonHeaderSize = sizeof(EFI_COMMON_SECTION_HEADER2);
    EFI_VERSION_SECTION versionHeader;
    if (!reader.read(commonHeaderSize, versionHeader))
        return U_INVALID_SECTION;
    const UINT32 headerSize = commonHeaderSize + sizeof(EFI_VERSION_SECTION);
    const UINT16 buildNumber = versionHeader.BuildNumber;
    const UINT8 type = sectionHeader.Type;

    UByteArray header = section.left(headerSize);
    UByteArray body = section.mid(headerSize);

    // Get info
    UString name = sectionTypeToUString(type) + (" section");
    UString info = usprintf("Type: %02Xh\nBuild number: %u", type, buildNumber);

    // Add tree item
    if (!probe) {
        index = model->addItem(localOffset, Types::Section, type, name, UString(), info, header, body,
                               UByteArray(), Movable, parent);
    }

    return U_SUCCESS;
}

USTATUS FfsParser::parsePostcodeSectionHeader(const UByteArray & section, const UINT32 localOffset,
                                              const UModelIndex & parent, UModelIndex & index, const bool probe)
{
    // Check sanity
    const ByteReader reader(section);
    EFI_COMMON_SECTION_HEADER sectionHeader;
    if (!reader.read(0, sectionHeader))
        return U_INVALID_SECTION;

    // Obtain required information from parent volume
    UINT8 ffsVersion = 2;
    VOLUME_RECORD volumeRecord;
    if (volumeFacts(parent, volumeRecord))
        ffsVersion = volumeRecord.ffsVersion;

    // Obtain header fields, which follow a longer common header in a section with an extended size
    UINT32 commonHeaderSize = sizeof(EFI_COMMON_SECTION_HEADER);
    if (ffsVersion == 3 && uint24ToUint32(sectionHeader.Size) == EFI_SECTION2_IS_USED)
        commonHeaderSize = sizeof(EFI_COMMON_SECTION_HEADER2);
    POSTCODE_SECTION postcodeHeader;
    if (!reader.read(commonHeaderSize, postcodeHeader))
        return U_INVALID_SECTION;
    const UINT32 headerSize = commonHeaderSize + sizeof(POSTCODE_SECTION);
    const UINT32 postCode = postcodeHeader.Postcode;
    const UINT8 type = sectionHeader.Type;

    UByteArray header = section.left(headerSize);
    UByteArray body = section.mid(headerSize);

    // Get info
    UString name = sectionTypeToUString(type) + (" section");
    UString info = usprintf("Type: %02Xh\nPostcode: %Xh", type, postCode);

    // Add tree item
    if (!probe) {
        index = model->addItem(localOffset, Types::Section, sectionHeader.Type, name, UString(), info, header,
                               body, UByteArray(), Movable, parent);
    }

    return U_SUCCESS;
}

USTATUS FfsParser::parseSectionBody(const UModelIndex & index)
{
    // Sanity check
    if (!index.isValid())
        return U_INVALID_PARAMETER;
    UByteArray header = model->header(index);
    EFI_COMMON_SECTION_HEADER sectionHeader;
    if (!ByteReader(header).read(0, sectionHeader))
        return U_INVALID_SECTION;

    switch (sectionHeader.Type) {
        // Encapsulation
        case EFI_SECTION_COMPRESSION:  return parseCompressedSectionBody(index);
        case EFI_SECTION_GUID_DEFINED: return parseGuidedSectionBody(index);
        case EFI_SECTION_DISPOSABLE:   return parseSections(model->body(index), index);
        // Leaf
        case EFI_SECTION_FREEFORM_SUBTYPE_GUID: return parseFreeformGuidedSectionBody(index);
        case EFI_SECTION_VERSION:               return parseVersionSectionBody(index);
        case EFI_SECTION_DXE_DEPEX:
        case EFI_SECTION_PEI_DEPEX:             return parseDepexSectionBody(index);
        case EFI_SECTION_MM_DEPEX:              return parseMmDepexSectionBody(index);
        case EFI_SECTION_TE:                    return parseTeImageSectionBody(index);
        case EFI_SECTION_PE32:
        case EFI_SECTION_PIC:
        case PHOENIX_SECTION_PE32:              return parsePeImageSectionBody(index);
        case EFI_SECTION_USER_INTERFACE:        return parseUiSectionBody(index);
        case EFI_SECTION_FIRMWARE_VOLUME_IMAGE: return parseRawArea(index);
        case EFI_SECTION_RAW:                   return parseRawSectionBody(index);
        // No parsing needed
        case EFI_SECTION_COMPATIBILITY16:
        case PHOENIX_SECTION_POSTCODE:
        case INSYDE_SECTION_POSTCODE:
        default:                          return U_SUCCESS;
    }
}

USTATUS FfsParser::parseFreeformGuidedSectionBody(const UModelIndex & index)
{
    // UEFIFind's default mode parses UEFI PI and what leads to it, so it searches the body for volumes only
    if (!nonPiParsing)
        return parseRawArea(index);

    // The GUID is the last field of the header, whose size depends on the size of the section
    const UByteArray subtypeGuid = model->header(index).right(sizeof(EFI_GUID));
    if (subtypeGuid == AMI_ROM_LAYOUT_SECTION_GUID && parseAmiOlderRomLayout(*this, index) == U_SUCCESS)
        return U_SUCCESS;
    if (subtypeGuid == AMI_CAPSULE_HEADER_SECTION_GUID && parseAmiCapsuleHeader(*this, index) == U_SUCCESS)
        return U_SUCCESS;
    if (subtypeGuid == SMBIOS_STATIC_DATA_SECTION_GUID && parseSmbiosTable(*this, index) == U_SUCCESS)
        return U_SUCCESS;
    // AMI's store of option ROMs keeps a UEFI driver in a section of this kind as a bare executable, without an
    // option ROM around it. It is shown like one in a raw section, and the section keeps its GUID as its name
    if (parsePeImageSectionBody(index, true) == U_SUCCESS)
        return U_SUCCESS;
    return parseRawArea(index);
}

// The packed sections of the files in HP's boot block backup hold areas of the flash instead of more sections.
// Returns whether the section is such a one
bool FfsParser::parseHpBootBlockSection(const UModelIndex & index)
{
    const UModelIndex block = model->parent(model->parent(index));
    if (!block.isValid() || model->type(block) != Types::HpBootBlock)
        return false;
    if (!mayUnpack(index))
        return true;
    // One of the files holds the end of the flash, on AMD platforms with the directories of the PSP in it
    UModelIndex imageIndex;
    if (model->header(model->parent(index)).left(sizeof(EFI_GUID)) != HP_BOOT_BLOCK_BIOS_FILE_GUID
        || parseNestedImage(NestedAmdFlashEnd, model->wholeBody(index), model->headerSize(index), index,
                            imageIndex)
            != U_SUCCESS)
        searchUnpackedData(index);
    return true;
}

USTATUS FfsParser::parseCompressedSectionBody(const UModelIndex & index)
{
    // Sanity check
    if (!index.isValid())
        return U_INVALID_PARAMETER;

    // Obtain required information from the section's record
    UINT8 compressionType = EFI_NOT_COMPRESSED;
    UINT32 uncompressedSize = model->bodySize(index);
    COMPRESSED_SECTION_RECORD sectionRecord;
    if (model->record(index, sectionRecord)) {
        compressionType = sectionRecord.compressionType;
        uncompressedSize = sectionRecord.uncompressedSize;
    }

    // Decompress section. The sections before it tell the format if its own data leave it open
    UINT8 algorithm = imageState.standardCompression;
    UINT32 dictionarySize = 0;
    UByteArray decompressed;
    const char* damage = NULL;
    USTATUS result =
        decompress(model->body(index), compressionType, algorithm, dictionarySize, decompressed, &damage);
    if (result) {
        msgError(SectionMessages::CompressedUnpackFailed,
                 UString("Decompression failed with error ") + errorCodeToUString(result), index);
        return U_SUCCESS;
    }
    if (compressionType == EFI_STANDARD_COMPRESSION && !damage)
        imageState.standardCompression = algorithm;

    // Check reported uncompressed size
    const bool sizeDiffers = uncompressedSize != (UINT32)decompressed.size();
    if (damage) {
        msgError(SectionMessages::CompressedDataDamaged, usprintf("Compressed data is damaged: %s", damage),
                 index);
    }
    else if (sizeDiffers) {
        msgError(SectionMessages::CompressedSizeDiffers,
                 usprintf("Decompressed size stored in header %Xh (%u) differs from actual %Xh (%u)",
                          uncompressedSize, uncompressedSize, (UINT32)decompressed.size(),
                          (UINT32)decompressed.size()),
                 index);
    }
    if (sizeDiffers) {
        model->addInfo(index,
                       usprintf("\nActual decompressed size: %Xh (%u)", (UINT32)decompressed.size(),
                                (UINT32)decompressed.size()));
    }

    // Add info
    model->addInfo(index, UString("\nCompression algorithm: ") + compressionTypeToUString(algorithm));
    const bool isLzma = algorithm == COMPRESSION_ALGORITHM_LZMA
        || algorithm == COMPRESSION_ALGORITHM_LZMA_INTEL_LEGACY
        || algorithm == COMPRESSION_ALGORITHM_LZMA_SPLIT_CODE;
    if (isLzma)
        model->addInfo(index, usprintf("\nLZMA dictionary size: %Xh", dictionarySize));

    // Set compression data, an item without uncompressed data can't be a compression boundary
    if (algorithm != COMPRESSION_ALGORITHM_NONE && decompressed.isEmpty()) {
        msgError(SectionMessages::CompressedDataEmpty, UString("Decompressed data is empty"), index);
    }
    else if (algorithm != COMPRESSION_ALGORITHM_NONE) {
        model->setUncompressedData(index, decompressed);
        model->setCompressed(index, true);
    }

    // Keep what the decompression found as a record of its own, beside the facts of the section header
    COMPRESSED_SECTION_BODY_RECORD bodyRecord = { };
    bodyRecord.algorithm = algorithm;
    bodyRecord.dictionarySize = dictionarySize;
    model->addRecord(index, bodyRecord);

    // Parse decompressed data
    if (parseHpBootBlockSection(index))
        return U_SUCCESS;
    return parseSections(decompressed, index);
}

USTATUS FfsParser::parseGuidedSectionBody(const UModelIndex & index)
{
    // Sanity check
    if (!index.isValid())
        return U_INVALID_PARAMETER;

    // Obtain required information from the section's record
    EFI_GUID guid = { 0, 0, 0, { 0, 0, 0, 0, 0, 0, 0, 0 } };
    GUIDED_SECTION_RECORD sectionRecord;
    if (model->record(index, sectionRecord)) {
        guid = sectionRecord.guid;
    }

    // Check if section requires processing
    UByteArray processed = model->body(index);
    UString info;
    bool parseCurrentSection = true;
    UINT8 algorithm = COMPRESSION_ALGORITHM_NONE;
    UINT32 dictionarySize = 0;
    UByteArray baGuid = UByteArray(reinterpret_cast<const char*>(&guid), sizeof(EFI_GUID));
    // Tiano compressed section
    if (baGuid == EFI_GUIDED_SECTION_TIANO) {
        const char* damage = NULL;
        algorithm = COMPRESSION_ALGORITHM_TIANO;
        USTATUS result = decompress(model->body(index), EFI_STANDARD_COMPRESSION, algorithm, dictionarySize,
                                    processed, &damage);
        if (result) {
            msgError(SectionMessages::TianoUnpackFailed,
                     UString("Decompression failed with error ") + errorCodeToUString(result), index);
            return U_SUCCESS;
        }
        if (damage) {
            msgError(SectionMessages::TianoDataDamaged, usprintf("Compressed data is damaged: %s", damage), index);
        }

        info = UString("\nCompression algorithm: ")
            + compressionTypeToUString(algorithm)
            + usprintf("\nDecompressed size: %Xh (%u)", (UINT32)processed.size(), (UINT32)processed.size());
    }
    // LZMA compressed section
    else if (baGuid == EFI_GUIDED_SECTION_LZMA
             || baGuid == EFI_GUIDED_SECTION_LZMA_HP
             || baGuid == EFI_GUIDED_SECTION_LZMA_MS) {
        USTATUS result =
            decompress(model->body(index), EFI_CUSTOMIZED_COMPRESSION, algorithm, dictionarySize, processed);
        if (result) {
            msgError(SectionMessages::LzmaUnpackFailed,
                     UString("Decompression failed with error ") + errorCodeToUString(result), index);
            return U_SUCCESS;
        }

        if (algorithm == COMPRESSION_ALGORITHM_LZMA) {
            info = UString("\nCompression algorithm: LZMA")
                + usprintf("\nDecompressed size: %Xh (%u)", (UINT32)processed.size(), (UINT32)processed.size())
                + usprintf("\nLZMA dictionary size: %Xh", dictionarySize);
        }
        else {
            info = UString("\nCompression algorithm: unknown");
            parseCurrentSection = false;
        }
    }
    // LZMAF86 compressed section
    else if (baGuid == EFI_GUIDED_SECTION_LZMAF86) {
        USTATUS result = decompress(model->body(index), EFI_CUSTOMIZED_COMPRESSION_LZMAF86, algorithm,
                                    dictionarySize, processed);
        if (result) {
            msgError(SectionMessages::Lzmaf86UnpackFailed,
                     UString("Decompression failed with error ") + errorCodeToUString(result), index);
            return U_SUCCESS;
        }

        if (algorithm == COMPRESSION_ALGORITHM_LZMAF86) {
            info = UString("\nCompression algorithm: LZMAF86")
                + usprintf("\nDecompressed size: %Xh (%u)", (UINT32)processed.size(), (UINT32)processed.size())
                + usprintf("\nLZMA dictionary size: %Xh", dictionarySize);
        }
        else {
            info = UString("\nCompression algorithm: unknown");
            parseCurrentSection = false;
        }
    }
    // GZip compressed section
    else if (baGuid == EFI_GUIDED_SECTION_GZIP) {
        USTATUS result = gzipDecompress(model->body(index), processed);
        if (result) {
            msgError(SectionMessages::GzipUnpackFailed,
                     UString("Decompression failed with error ") + errorCodeToUString(result), index);
            return U_SUCCESS;
        }

        algorithm = COMPRESSION_ALGORITHM_GZIP;
        info = UString("\nCompression algorithm: GZip")
            + usprintf("\nDecompressed size: %Xh (%u)", (UINT32)processed.size(), (UINT32)processed.size());
    }
    // Zlib compressed section
    else if (baGuid == EFI_GUIDED_SECTION_ZLIB_AMD) {
        USTATUS result = zlibDecompress(model->body(index), processed);
        if (result) {
            msgError(SectionMessages::ZlibUnpackFailed,
                     UString("Decompression failed with error ") + errorCodeToUString(result), index);
            return U_SUCCESS;
        }

        algorithm = COMPRESSION_ALGORITHM_ZLIB;
        info = UString("\nCompression algorithm: Zlib")
            + usprintf("\nDecompressed size: %Xh (%u)", (UINT32)processed.size(), (UINT32)processed.size());
    }
    // Brotli compressed section
    else if (baGuid == EFI_GUIDED_SECTION_BROTLI) {
        USTATUS result = brotliDecompress(model->body(index), processed);
        if (result) {
            msgError(SectionMessages::BrotliUnpackFailed,
                     UString("Decompression failed with error ") + errorCodeToUString(result), index);
            return U_SUCCESS;
        }

        algorithm = COMPRESSION_ALGORITHM_BROTLI;
        info = UString("\nCompression algorithm: Brotli")
            + usprintf("\nDecompressed size: %Xh (%u)", (UINT32)processed.size(), (UINT32)processed.size());
    }

    // Add info
    model->addInfo(index, info);

    // Keep what the decompression found as a record of its own, beside the facts of the section header
    GUIDED_SECTION_BODY_RECORD bodyRecord = { };
    bodyRecord.dictionarySize = dictionarySize;
    model->addRecord(index, bodyRecord);

    // Set compression data, an item without uncompressed data can't be a compression boundary
    if (algorithm != COMPRESSION_ALGORITHM_NONE && processed.isEmpty()) {
        msgError(SectionMessages::GuidedDataEmpty, UString("Decompressed data is empty"), index);
    }
    else if (algorithm != COMPRESSION_ALGORITHM_NONE) {
        model->setUncompressedData(index, processed);
        model->setCompressed(index, true);
        addPspDecompression(index);
    }

    if (!parseCurrentSection) {
        msgError(SectionMessages::GuidedNotProcessed, UString("GUID defined section can not be processed"), index);
        return U_SUCCESS;
    }

    if (model->compressed(index) && parseHpBootBlockSection(index))
        return U_SUCCESS;
    return parseSections(processed, index, false);
}

USTATUS FfsParser::parseVersionSectionBody(const UModelIndex & index)
{
    // Sanity check
    if (!index.isValid())
        return U_INVALID_PARAMETER;

    // Add info
    UByteArray body = model->body(index);
    model->addInfo(index, UString("\nVersion string: ") + uFromUcs2(body.constData(), body.size()));

    return U_SUCCESS;
}

USTATUS FfsParser::parseMmDepexSectionBody(const UModelIndex & index)
{
    // Older drivers of Intel keep the string packs of the Framework's HII in a section of the type that PI gave to
    // MM dependencies later
    if (addStringPacks(*this, index))
        return U_SUCCESS;
    return parseDepexSectionBody(index);
}

USTATUS FfsParser::parseDepexSectionBody(const UModelIndex & index)
{
    // Sanity check
    if (!index.isValid())
        return U_INVALID_PARAMETER;

    UByteArray body = model->body(index);
    UString parsed;

    // Check data to be present
    if (body.size() < 2) { // 2 is a minimal sane value, i.e TRUE + END
        msgError(DepexMessages::TooShort, UString("DEPEX section too short"), index);
        return U_DEPEX_PARSE_FAILED;
    }

    const ByteReader reader(body);
    const UINT32 size = (UINT32)body.size();
    UINT32 offset = 0;
    UINT8 opcode = 0;
    EFI_GUID guid;

    // Special cases of first opcode
    (void)reader.read(0, opcode);
    switch (opcode) {
        case EFI_DEP_BEFORE:
            if (size != 2 * EFI_DEP_OPCODE_SIZE + sizeof(EFI_GUID)) {
                msgError(DepexMessages::BeforeTooLong,
                         UString("DEPEX section too long for a section starting with BEFORE opcode"), index);
                return U_SUCCESS;
            }
            (void)reader.read(EFI_DEP_OPCODE_SIZE, guid);
            parsed += UString("\nBEFORE ") + guidToUString(guid);
            offset += EFI_DEP_OPCODE_SIZE + sizeof(EFI_GUID);
            if (!reader.read(offset, opcode) || opcode != EFI_DEP_END) {
                msgError(DepexMessages::BeforeWithoutEnd, UString("DEPEX section ends with non-END opcode"),
                         index);
                return U_SUCCESS;
            }
            break;
        case EFI_DEP_AFTER:
            if (size != 2 * EFI_DEP_OPCODE_SIZE + sizeof(EFI_GUID)) {
                msgError(DepexMessages::AfterTooLong,
                         UString("DEPEX section too long for a section starting with AFTER opcode"), index);
                return U_SUCCESS;
            }
            (void)reader.read(EFI_DEP_OPCODE_SIZE, guid);
            parsed += UString("\nAFTER ") + guidToUString(guid);
            offset += EFI_DEP_OPCODE_SIZE + sizeof(EFI_GUID);
            if (!reader.read(offset, opcode) || opcode != EFI_DEP_END) {
                msgError(DepexMessages::AfterWithoutEnd, UString("DEPEX section ends with non-END opcode"), index);
                return U_SUCCESS;
            }
            break;
        case EFI_DEP_SOR:
            if (size <= 2 * EFI_DEP_OPCODE_SIZE) {
                msgError(DepexMessages::SorTooShort,
                         UString("DEPEX section too short for a section starting with SOR opcode"), index);
                return U_SUCCESS;
            }
            parsed += UString("\nSOR");
            offset += EFI_DEP_OPCODE_SIZE;
            break;
    }

    // Parse the rest of depex
    while (reader.read(offset, opcode)) {
        switch (opcode) {
            case EFI_DEP_BEFORE: {
                msgError(DepexMessages::BeforeMisplaced, UString("DEPEX section with a misplaced BEFORE opcode"),
                         index);
                return U_SUCCESS;
            }
            case EFI_DEP_AFTER: {
                msgError(DepexMessages::AfterMisplaced, UString("DEPEX section with a misplaced AFTER opcode"),
                         index);
                return U_SUCCESS;
            }
            case EFI_DEP_SOR: {
                msgError(DepexMessages::SorMisplaced, UString("DEPEX section with a misplaced SOR opcode"), index);
                return U_SUCCESS;
            }
            case EFI_DEP_PUSH:
                // Check that the rest of depex has correct size
                if (size - offset <= EFI_DEP_OPCODE_SIZE + sizeof(EFI_GUID)) {
                    parsed.clear();
                    msgError(DepexMessages::PushTooShort,
                             UString("The rest of DEPEX section too short for PUSH opcode"), index);
                    return U_SUCCESS;
                }
                (void)reader.read(offset + EFI_DEP_OPCODE_SIZE, guid);
                parsed += UString("\nPUSH ") + guidToUString(guid);
                offset += EFI_DEP_OPCODE_SIZE + sizeof(EFI_GUID);
                break;
            case EFI_DEP_AND:
                parsed += UString("\nAND");
                offset += EFI_DEP_OPCODE_SIZE;
                break;
            case EFI_DEP_OR:
                parsed += UString("\nOR");
                offset += EFI_DEP_OPCODE_SIZE;
                break;
            case EFI_DEP_NOT:
                parsed += UString("\nNOT");
                offset += EFI_DEP_OPCODE_SIZE;
                break;
            case EFI_DEP_TRUE:
                parsed += UString("\nTRUE");
                offset += EFI_DEP_OPCODE_SIZE;
                break;
            case EFI_DEP_FALSE:
                parsed += UString("\nFALSE");
                offset += EFI_DEP_OPCODE_SIZE;
                break;
            case EFI_DEP_END:
                parsed += UString("\nEND");
                offset += EFI_DEP_OPCODE_SIZE;
                // Check that END is the last opcode
                if (offset < size) {
                    msgError(DepexMessages::OpcodesAfterEnd, UString("DEPEX section has opcodes after END opcode"),
                             index);
                    return U_SUCCESS;
                }
                break;
            default:
                msgWarning(DepexMessages::OpcodeUnknown,
                           usprintf("DEPEX section with unknown opcode %02Xh", opcode), index);
                // No further parsing required
                return U_SUCCESS;
        }
    }

    // Add info
    model->addInfo(index, UString("\nParsed expression:") + parsed);

    return U_SUCCESS;
}

USTATUS FfsParser::parseUiSectionBody(const UModelIndex & index)
{
    // Sanity check
    if (!index.isValid())
        return U_INVALID_PARAMETER;

    const auto body = model->body(index);
    UString text = uFromUcs2(body.constData(), body.size());

    // Add info
    model->addInfo(index, UString("\nText: ") + text);

    // Rename parent file
    model->setText(model->findParentOfType(index, Types::File), text);

    return U_SUCCESS;
}

USTATUS FfsParser::parseAprioriRawSection(const UByteArray & body, UString & parsed)
{
    // Sanity check
    if (body.size() % sizeof(EFI_GUID)) {
        msgError(SectionMessages::AprioriSizeInvalid,
                 UString("Apriori file has size that is not a multiple of 16"));
    }
    parsed.clear();
    std::vector<EFI_GUID> guids;
    if (ByteReader(body).readArray(0, body.size() / sizeof(EFI_GUID), guids)) {
        for (size_t i = 0; i < guids.size(); i++)
            parsed += "\n" + guidToUString(guids[i]);
    }

    return U_SUCCESS;
}

USTATUS FfsParser::parseRawSectionBody(const UModelIndex & index)
{
    // Sanity check
    if (!index.isValid())
        return U_INVALID_PARAMETER;

    // Check for apriori file
    UModelIndex parentFile = model->findParentOfType(index, Types::File);
    if (!parentFile.isValid())
        return U_INVALID_RAW_AREA;

    // Get the parent file's GUID
    UByteArray parentFileGuid(model->header(parentFile).constData(), sizeof(EFI_GUID));

    // The firmware accepts capsules signed with the key in an AMI key file, or with keys it signs. The section is
    // then parsed as before, as nothing else is known about it
    if (nonPiParsing && parentFileGuid == AMI_FW_KEY_FILE_GUID) {
        const UByteArray key = model->body(index);
        const UString leakedKey = key.size() == 256
            ? leakedKeyLookup(rsa2048PublicKeyPem(reinterpret_cast<const UINT8*>(key.constData())))
            : UString();
        if (!leakedKey.isEmpty()) {
            model->addInfo(index, leakedKeyInfo("Key is leaked", leakedKey));
            msgWarning(AmiMessages::FirmwareKeyLeaked,
                       UString("AMI firmware key is leaked (")
                           + leakedKey
                           + UString("), anyone can sign capsules this firmware accepts"),
                       index);
        }
    }

    // Apple describes the firmware in a text of this file: its model, version and build date. In some firmware the
    // text is only a line break, which says nothing
    if (nonPiParsing && parentFileGuid == EFI_APPLE_ROM_INFO_FILE_GUID) {
        const UByteArray body = model->body(index);
        const UString romInformation = uFromLatin1(body.constData(), (size_t)body.size());
        if (romInformation.isEmpty() || romInformation == UString("\n"))
            return U_SUCCESS;

        const UString text = UString("Apple ROM information:\n") + romInformation;
        model->addInfoLine(index, text);
        model->addInfoLine(parentFile, text);
        return U_SUCCESS;
    }

    if (parentFileGuid == EFI_PEI_APRIORI_FILE_GUID) { // PEI apriori file
        // Set parent file text
        model->setText(parentFile, UString("PEI apriori file"));
        // Parse apriori file list
        UString str;
        USTATUS result = parseAprioriRawSection(model->body(index), str);
        if (!result && !str.isEmpty())
            model->addInfo(index, UString("\nFile list:") + str);
        return result;
    }
    else if (parentFileGuid == EFI_DXE_APRIORI_FILE_GUID) { // DXE apriori file
        // Rename parent file
        model->setText(parentFile, UString("DXE apriori file"));
        // Parse apriori file list
        UString str;
        USTATUS result = parseAprioriRawSection(model->body(index), str);
        if (!result && !str.isEmpty())
            model->addInfo(index, UString("\nFile list:") + str);
        return result;
    }

    // UEFIFind's default mode parses UEFI PI and what leads to it. Of raw sections, PI knows only apriori files,
    // so the others are searched for volumes only, which it then looks for
    if (!nonPiParsing)
        return parseRawArea(index);

    if (parentFileGuid == NVRAM_NVAR_EXTERNAL_DEFAULTS_FILE_GUID) { // AMI NVRAM external defaults
        // Rename parent file
        model->setText(parentFile, UString("NVRAM external defaults"));
        // Parse NVAR area
        return parseNvarStore(index);
    }
    else if (parentFileGuid == PHOENIX_EVSA_FILE_GUID) { // Phoenix NVRAM external defaults
        // Rename parent file
        model->setText(parentFile, UString("Phoenix NVRAM EVSA"));
        // Parse NVAR area
        return nvramParser->parseNvramVolumeBody(index);
    }
    else if (isAmiHashFile(parentFileGuid)) {
        return parseAmiHashFile(*this, parentFileGuid, index);
    }
    else if (parentFileGuid == PHOENIX_CMOS_MAP_FILE_GUID && parsePhoenixCmosMap(*this, index) == U_SUCCESS) {
        return U_SUCCESS;
    }
    const bool hasSettings =
        parentFileGuid == DEFAULT_SETTINGS_FILE_GUID || parentFileGuid == SHORT_DEFAULT_SETTINGS_FILE_GUID;
    if (hasSettings && parseDefaultSettings(*this, index) == U_SUCCESS)
        return U_SUCCESS;
    if (addPackageOffsets(*this, index))
        return U_SUCCESS;

    // Brute-force mode tries the body as an image once the normal parse is done, which it keeps
    if (bruteForce)
        bruteForceImageBodies.push_back(index);
    if (parseAmiNvar(*this, index, true) == U_SUCCESS) {
        // Rename parent file
        model->setName(index, UString(sectionTypeToUString(EFI_SECTION_RAW) + " section with NVAR store"));
        return U_SUCCESS;
    }
    else if (parsePeImageSectionBody(index, true) == U_SUCCESS) {
        // Rename parent file
        model->setName(index, UString(sectionTypeToUString(EFI_SECTION_RAW) + " section with PE32 image"));
        return U_SUCCESS;
    }
    else if (parseTeImageSectionBody(index, true) == U_SUCCESS) {
        // Rename parent file
        model->setName(index, UString(sectionTypeToUString(EFI_SECTION_RAW) + " section with TE image"));
        return U_SUCCESS;
    }
    else if (parseAcpiTableBody(index) == U_SUCCESS) {
        return U_SUCCESS;
    }

    // Parse as raw area
    return parseRawArea(index);
}


// Adds the ACPI table that fills a raw section as the section's child
USTATUS FfsParser::parseAcpiTableBody(const UModelIndex & index)
{
    UModelIndex tableIndex;
    return parseAcpiTable(model->body(index), (UINT32)model->header(index).size(), index, tableIndex);
}

// Adds the ACPI table that fills the given bytes as a child of parent, at localOffset in its data
USTATUS FfsParser::parseAcpiTable(const UByteArray & table, const UINT32 localOffset, const UModelIndex & parent,
                                  UModelIndex & index)
{
    EFI_ACPI_DESCRIPTION_HEADER header;
    if (!ByteReader(table).read(0, header)
        || header.Length != (UINT64)table.size()
        || !acpiSignatureValid(header.Signature))
        return U_INVALID_IMAGE;

    // A store that begins with a signature and its length twice, such as NSDB, is no table, which has its
    // revision, checksum and OEM ID there. Empty IDs say nothing, as many tables leave them to the installer
    UINT32 secondLength = 0;
    if (ByteReader(table).read(offsetof(EFI_ACPI_DESCRIPTION_HEADER, Revision), secondLength)
        && secondLength == header.Length)
        return U_INVALID_IMAGE;

    // FACS shares only the signature and length with the common header, so all of it is body
    const UString signature = paddedString(header.Signature, sizeof(header.Signature));
    const bool facs = (signature == UString("FACS"));
    const UINT32 headerSize = facs ? 0 : sizeof(EFI_ACPI_DESCRIPTION_HEADER);
    UINT8 subtype = Subtypes::DataAcpiTable;
    if (facs)
        subtype = Subtypes::FacsAcpiTable;
    else if (signature == UString("DSDT") || signature == UString("SSDT") || signature == UString("PSDT"))
        subtype = Subtypes::AmlAcpiTable;

    UString text = signature;
    UString info = UString("Signature: ") + signature;
    if (!facs) {
        // The OEM table ID tells apart the many SSDTs of an image, so the text shows it too
        const UString oemTableId = paddedString(header.OemTableId, sizeof(header.OemTableId));
        if (!oemTableId.isEmpty())
            text += UString(" ") + oemTableId;

        // Most tables built from C leave the checksum zero for the installer to fill in, so only a wrong
        // checksum that isn't zero is invalid
        const UINT8 sum = calculateSum8(reinterpret_cast<const UINT8*>(table.constData()), header.Length);
        info += usprintf("\nRevision: %02Xh\nChecksum: %02Xh", header.Revision, header.Checksum);
        if (sum)
            info += UString(header.Checksum ? ", invalid" : ", not set")
                + usprintf(", should be %02Xh", (UINT8)(header.Checksum - sum));
        else
            info += UString(", valid");
        info += UString("\nOEM ID: ") + paddedString(header.OemId, sizeof(header.OemId));
        info += UString("\nOEM table ID: ") + oemTableId;
        info += usprintf("\nOEM revision: %08Xh", header.OemRevision);
        info += UString("\nCreator ID: ") + paddedString(header.CreatorId, sizeof(header.CreatorId));
        info += usprintf("\nCreator revision: %08Xh", header.CreatorRevision);
    }

    index = model->addItem(localOffset, Types::AcpiTable, subtype, UString("ACPI table"), text, info,
                           table.left(headerSize), table.mid(headerSize), UByteArray(), Movable, parent);
    return U_SUCCESS;
}

// Some vendors scramble a PE image to hide it: they erase its DOS signature, then invert each byte and swap its
// nibbles, except for four values that stay as they are. The same step applied again restores the bytes
static void unscramble(UINT8* data, const size_t size)
{
    for (size_t i = 0; i < size; i++) {
        const UINT8 byte = data[i];
        if (byte != 0x33 && byte != 0x55 && byte != 0xAA && byte != 0xCC)
            data[i] = (UINT8) ~((byte >> 4) | (byte << 4));
    }
}

// Any data can be unscrambled, so it is a PE image only if the header found leads to a PE signature
static bool isScrambledPeImage(const UByteArray & body)
{
    const ByteReader reader(body);
    EFI_IMAGE_DOS_HEADER dosHeader;
    if (!reader.read(0, dosHeader) || dosHeader.e_magic == EFI_IMAGE_DOS_SIGNATURE)
        return false;
    unscramble(reinterpret_cast<UINT8*>(&dosHeader), sizeof(dosHeader));
    EFI_IMAGE_PE_HEADER peHeader;
    if (!reader.read(dosHeader.e_lfanew, peHeader))
        return false;
    unscramble(reinterpret_cast<UINT8*>(&peHeader), sizeof(peHeader));
    return peHeader.Signature == EFI_IMAGE_PE_SIGNATURE;
}

USTATUS FfsParser::parsePeImageSectionBody(const UModelIndex & index, const bool probe)
{
    // Sanity check
    if (!index.isValid())
        return U_INVALID_PARAMETER;

    // Get section body
    UByteArray body = model->wholeBody(index);
    const bool scrambled = isScrambledPeImage(body);
    if (scrambled)
        unscramble(reinterpret_cast<UINT8*>(body.data()), (size_t)body.size());
    const ByteReader reader(body);
    EFI_IMAGE_DOS_HEADER dosHeader;
    if (!reader.read(0, dosHeader)) {
        if (probe)
            return U_INVALID_IMAGE;
        msgError(PeMessages::SmallerThanDosHeader, UString("Section body size is smaller than DOS header size"),
                 index);
        return U_SUCCESS;
    }

    UString info;
    if (dosHeader.e_magic == PCI_EXPANSION_ROM_SIGNATURE && !probe) {
        // Some vendors put a legacy option ROM into a PE32 section. Its size byte counts 512-byte blocks, and
        // the PCI data structure it points to names the device
        UINT8 blocks = 0;
        (void)reader.read(2, blocks);
        UString romSize = usprintf("%02Xh (%Xh bytes)", blocks, blocks * 512u);
        if (blocks * 512u > (UINT32)body.size())
            romSize += UString(", more than the section holds");
        ItemInfo romInfo;
        romInfo.text("DOS signature", usprintf("%04Xh, a legacy option ROM's", dosHeader.e_magic));
        romInfo.phrases("Option ROM size", romSize);
        info += romInfo.below();
        info += optionRomDeviceInfo(reader, 0).below();
        model->setText(index, UString("Legacy option ROM"));
        msgWarning(PeMessages::LegacyOptionRom, UString("PE32 image section holds a legacy option ROM"), index);
        model->addInfo(index, info);
        return U_SUCCESS;
    }
    if (dosHeader.e_magic != EFI_IMAGE_DOS_SIGNATURE && !scrambled) {
        if (probe)
            return U_INVALID_IMAGE;
        // MSI keeps pictures and data on its boards in PE32 sections
        UString text;
        ItemInfo contentInfo;
        if (isMsiData(body, text, contentInfo) || isPicture(body, text, contentInfo)) {
            model->setText(index, text);
            model->addInfo(index, contentInfo.below());
            return U_SUCCESS;
        }
        info += usprintf("\nDOS signature: %04Xh, invalid", dosHeader.e_magic);
        msgError(PeMessages::DosSignatureInvalid, UString("PE32 image with invalid DOS signature"), index);
        model->addInfo(index, info);
        return U_SUCCESS;
    }

    EFI_IMAGE_PE_HEADER peHeader;
    if (!reader.read(dosHeader.e_lfanew, peHeader)) {
        if (probe)
            return U_INVALID_IMAGE;
        info += UString("\nDOS header: invalid");
        msgError(PeMessages::DosHeaderInvalid, UString("PE32 image with invalid DOS header"), index);
        model->addInfo(index, info);
        return U_SUCCESS;
    }

    if (peHeader.Signature != EFI_IMAGE_PE_SIGNATURE) {
        if (probe)
            return U_INVALID_IMAGE;
        info += usprintf("\nPE signature: %08Xh, invalid", peHeader.Signature);
        msgError(PeMessages::PeSignatureInvalid, UString("PE32 image with invalid PE signature"), index);
        model->addInfo(index, info);
        return U_SUCCESS;
    }

    const UINT64 imageFileHeaderOffset = (UINT64)dosHeader.e_lfanew + sizeof(EFI_IMAGE_PE_HEADER);
    EFI_IMAGE_FILE_HEADER imageFileHeader;
    if (!reader.read(imageFileHeaderOffset, imageFileHeader)) {
        if (probe)
            return U_INVALID_IMAGE;
        info += UString("\nPE header: invalid");
        msgError(PeMessages::PeHeaderInvalid, UString("PE32 image with invalid PE header"), index);
        model->addInfo(index, info);
        return U_SUCCESS;
    }
    noteSecCoreMachine(index, imageFileHeader.Machine);

    if (scrambled) {
        ItemInfo scrambledInfo;
        scrambledInfo.text("Scrambled", UString("Yes, bytes inverted and their nibbles swapped"));
        scrambledInfo.text("  Bytes left as they are", UString("33h, 55h, AAh, CCh"));
        info += scrambledInfo.below();
    }
    info += usprintf("\nDOS signature: %04Xh%s\nPE signature: %08Xh", dosHeader.e_magic,
                     dosHeader.e_magic == 0 ? ", erased" : "", peHeader.Signature)
        + UString("\nMachine type: ")
        + machineTypeToUString(imageFileHeader.Machine)
        + usprintf("\nNumber of sections: %u\nCharacteristics: %04Xh", imageFileHeader.NumberOfSections,
                   imageFileHeader.Characteristics);

    // The optional header of a PE32+ image is longer than that of a PE32 one, its magic says which one must fit
    const UINT64 optionalHeaderOffset = imageFileHeaderOffset + sizeof(EFI_IMAGE_FILE_HEADER);
    UINT16 magic = 0;
    EFI_IMAGE_OPTIONAL_HEADER32 optionalHeader32;
    EFI_IMAGE_OPTIONAL_HEADER64 optionalHeader64;
    if (!reader.read(optionalHeaderOffset, magic)
        || (magic == EFI_IMAGE_PE_OPTIONAL_HDR64_MAGIC ? !reader.read(optionalHeaderOffset, optionalHeader64)
                                                       : !reader.read(optionalHeaderOffset, optionalHeader32))) {
        if (probe)
            return U_INVALID_IMAGE;
        info += UString("\nPE optional header: invalid");
        msgError(PeMessages::OptionalHeaderInvalid, UString("PE32 image with invalid PE optional header"), index);
        model->addInfo(index, info);
        return U_SUCCESS;
    }

    UINT64 imageBase = 0;
    EFI_IMAGE_DATA_DIRECTORY relocationDirectory = { };
    EFI_IMAGE_DATA_DIRECTORY debugDirectory = { };
    if (magic == EFI_IMAGE_PE_OPTIONAL_HDR32_MAGIC) {
        imageBase = optionalHeader32.ImageBase;
        if (optionalHeader32.NumberOfRvaAndSizes > EFI_IMAGE_DIRECTORY_ENTRY_BASERELOC)
            relocationDirectory = optionalHeader32.DataDirectory[EFI_IMAGE_DIRECTORY_ENTRY_BASERELOC];
        if (optionalHeader32.NumberOfRvaAndSizes > EFI_IMAGE_DIRECTORY_ENTRY_DEBUG)
            debugDirectory = optionalHeader32.DataDirectory[EFI_IMAGE_DIRECTORY_ENTRY_DEBUG];
        info += usprintf("\nOptional header signature: %04Xh\nSubsystem: %04Xh\nAddress of entry point: %Xh\n"
                         "Base of code: %Xh\nImage base: %Xh",
                         optionalHeader32.Magic, optionalHeader32.Subsystem, optionalHeader32.AddressOfEntryPoint,
                         optionalHeader32.BaseOfCode, optionalHeader32.ImageBase);
    }
    else if (magic == EFI_IMAGE_PE_OPTIONAL_HDR64_MAGIC) {
        imageBase = optionalHeader64.ImageBase;
        if (optionalHeader64.NumberOfRvaAndSizes > EFI_IMAGE_DIRECTORY_ENTRY_BASERELOC)
            relocationDirectory = optionalHeader64.DataDirectory[EFI_IMAGE_DIRECTORY_ENTRY_BASERELOC];
        if (optionalHeader64.NumberOfRvaAndSizes > EFI_IMAGE_DIRECTORY_ENTRY_DEBUG)
            debugDirectory = optionalHeader64.DataDirectory[EFI_IMAGE_DIRECTORY_ENTRY_DEBUG];
        info += usprintf("\nOptional header signature: %04Xh\nSubsystem: %04Xh\nAddress of entry point: %Xh\n"
                         "Base of code: %Xh\nImage base: %" PRIX64 "h",
                         optionalHeader64.Magic, optionalHeader64.Subsystem, optionalHeader64.AddressOfEntryPoint,
                         optionalHeader64.BaseOfCode, optionalHeader64.ImageBase);
    }
    else {
        if (probe)
            return U_INVALID_IMAGE;
        info += usprintf("\nOptional header signature: %04Xh, unknown", magic);
        msgError(PeMessages::OptionalHeaderSignatureInvalid,
                 UString("PE32 image with invalid optional PE header signature"), index);
    }

    model->addInfo(index, info);
    addBuildPath(index,
                 buildPathOfPe(reader, optionalHeaderOffset + imageFileHeader.SizeOfOptionalHeader,
                               imageFileHeader.NumberOfSections, debugDirectory));

    // The image base and the relocations say whether a builder may move the image, once the second pass knows
    // where it lies; an image whose linker stripped the relocations can't be rebased, whatever directory is left,
    // and in a scrambled one they don't apply to the bytes it has
    if (!scrambled && (magic == EFI_IMAGE_PE_OPTIONAL_HDR32_MAGIC || magic == EFI_IMAGE_PE_OPTIONAL_HDR64_MAGIC)) {
        PE32_IMAGE_SECTION_RECORD peRecord = { };
        peRecord.imageBase = imageBase;
        (void)addRecord(index, peRecord);
        IMAGE_RELOCATIONS_RECORD relocationsRecord = { };
        if (imageFileHeader.Characteristics & EFI_IMAGE_FILE_RELOCS_STRIPPED)
            relocationsRecord.relocations = ImageRelocations::Stripped;
        else if (relocationDirectory.Size != 0)
            relocationsRecord.relocations = ImageRelocations::Present;
        (void)addRecord(index, relocationsRecord);
    }

    checkTrustedKeyHashes(*this, index, body);

    // Search for AMD Microcode in certain PE images
    searchForAmdMicrocode(*this, index);

    splitExecutableAtBiosInfo(index);

    return U_SUCCESS;
}


// The file an image section belongs to says whether it is SEC code, and only x86 SEC code needs a VTF
void FfsParser::noteSecCoreMachine(const UModelIndex & index, const UINT16 machine)
{
    if (machine != EFI_IMAGE_FILE_MACHINE_I386 && machine != EFI_IMAGE_FILE_MACHINE_AMD64)
        return;
    for (UModelIndex parent = index.parent(); parent.isValid(); parent = parent.parent()) {
        if (model->type(parent) == Types::File) {
            if (model->subtype(parent) == EFI_FV_FILETYPE_SECURITY_CORE)
                imageState.x86SecCoreFound = true;
            return;
        }
    }
}

USTATUS FfsParser::parseTeImageSectionBody(const UModelIndex & index, const bool probe)
{
    // Check sanity
    if (!index.isValid())
        return U_INVALID_PARAMETER;

    // Get section body
    UByteArray body = model->body(index);
    EFI_IMAGE_TE_HEADER teHeader;
    if (!ByteReader(body).read(0, teHeader)) {
        if (probe)
            return U_INVALID_IMAGE;
        msgError(PeMessages::SmallerThanTeHeader, UString("Section body size is smaller than TE header size"),
                 index);
        return U_SUCCESS;
    }

    UString info;
    if (teHeader.Signature != EFI_IMAGE_TE_SIGNATURE) {
        if (probe)
            return U_INVALID_IMAGE;
        info += usprintf("\nSignature: %04Xh, invalid", teHeader.Signature);
        msgError(PeMessages::TeSignatureInvalid, UString("TE image with invalid TE signature"), index);
    }
    else {
        noteSecCoreMachine(index, teHeader.Machine);
        info += usprintf("\nSignature: %04Xh", teHeader.Signature)
            + UString("\nMachine type: ")
            + machineTypeToUString(teHeader.Machine)
            + usprintf("\nNumber of sections: %u\nSubsystem: %02Xh\nStripped size: %Xh (%u)\n"
                       "Base of code: %Xh\nAddress of entry point: %Xh\nImage base: %" PRIX64
                       "h\nAdjusted image base: %" PRIX64 "h",
                       teHeader.NumberOfSections, teHeader.Subsystem, teHeader.StrippedSize, teHeader.StrippedSize,
                       teHeader.BaseOfCode, teHeader.AddressOfEntryPoint, teHeader.ImageBase,
                       teHeader.ImageBase + teHeader.StrippedSize - sizeof(EFI_IMAGE_TE_HEADER));
    }

    // Add the TE record
    TE_IMAGE_SECTION_RECORD teRecord = { };
    teRecord.originalImageBase = (UINT32)teHeader.ImageBase;
    teRecord.adjustedImageBase =
        (UINT32)(teHeader.ImageBase + teHeader.StrippedSize - sizeof(EFI_IMAGE_TE_HEADER));
    model->addRecord(index, teRecord);
    if (teHeader.Signature == EFI_IMAGE_TE_SIGNATURE) {
        IMAGE_RELOCATIONS_RECORD relocationsRecord = { };
        relocationsRecord.relocations =
            teHeader.DataDirectory[0].Size != 0 ? ImageRelocations::Present : ImageRelocations::None;
        (void)addRecord(index, relocationsRecord);
    }

    // Add TE info
    model->addInfo(index, info);
    if (teHeader.Signature == EFI_IMAGE_TE_SIGNATURE)
        addBuildPath(index, buildPathOfTe(ByteReader(body), teHeader));

    checkTrustedKeyHashes(*this, index, body);

    // Search for AMD Microcode in certain TE images
    searchForAmdMicrocode(*this, index);

    splitExecutableAtBiosInfo(index);

    return U_SUCCESS;
}

// The name in the path waits until the files are whole, as a UI section can follow the image
void FfsParser::addBuildPath(const UModelIndex & index, const std::string & path)
{
    if (path.empty())
        return;
    ItemInfo info;
    info.text("Build path", UString(path.c_str()));
    model->addInfo(index, info.below());
    const std::string name = moduleNameOfBuildPath(path);
    if (!name.empty())
        builtModules.push_back(std::make_pair(index, UString(name.c_str())));
}

// Files without a UI section, and images outside of a file, have no other name
void FfsParser::nameBuiltModules()
{
    for (size_t i = 0; i < builtModules.size(); i++) {
        UModelIndex module = builtModules[i].first;
        if (model->type(module) != Types::ExecutableImage)
            module = model->findParentOfType(module, Types::File);
        if (!module.isValid() || !model->text(module).isEmpty())
            continue;
        model->setText(module, builtModules[i].second);
        model->addInfoLine(module, UString("Module name: ") + builtModules[i].second);
    }
    builtModules.clear();
}

// Adds a PE or TE image found outside of a section, which parseExecutableImage fills then
UModelIndex FfsParser::addExecutableImage(const UByteArray & image, const UINT32 localOffset,
                                          const UModelIndex & parent)
{
    UINT16 signature = 0;
    (void)ByteReader(image).read(0, signature);
    const bool te = (signature == EFI_IMAGE_TE_SIGNATURE);
    return model->addItem(localOffset, Types::ExecutableImage,
                          te ? Subtypes::TeExecutableImage : Subtypes::Pe32ExecutableImage,
                          UString(te ? "TE image" : "PE32 image"), UString(), UString(), UByteArray(), image,
                          UByteArray(), Movable, parent);
}

USTATUS FfsParser::parseNvarStore(const UModelIndex & index, const UINT32 partOffset, const UINT32 partSize)
{
    if (!nonPiParsing)
        return U_SUCCESS;
    return parseAmiNvar(*this, index, false, partOffset, partSize);
}

void FfsParser::parseNvramStores(const UModelIndex & index)
{
    (void)nvramParser->parseNvramVolumeBody(index);
}

void FfsParser::parseExecutable(const UByteArray & image, const UINT32 localOffset, const UModelIndex & parent)
{
    parseExecutableImage(addExecutableImage(image, localOffset, parent));
}

// The image sections' parsers add the info, as they read only the body of an item
void FfsParser::parseExecutableImage(const UModelIndex & index)
{
    if (model->subtype(index) == Subtypes::TeExecutableImage)
        (void)parseTeImageSectionBody(index, false);
    else
        (void)parsePeImageSectionBody(index, false);

    // They add it after a section's own, so it starts with a line break this item has no use for
    const UString info = model->info(index);
    if (info.length() > 0 && info[0] == '\n')
        model->setInfo(index, info.mid(1, info.length() - 1));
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
        checkProtectedRanges(index);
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
        checkUnmappedProtectedRanges(index);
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

    splitExecutableAtFit();
    if (nonPiParsing)
        followIntelFit(*this, index);

    // Check protected ranges
    checkProtectedRanges(index);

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

void FfsParser::addPspDecompression(const UModelIndex & index)
{
    if (!model->inImage(index))
        return;
    const UINT64 base = model->base(index);
    const UINT64 end = base + model->fullSize(index);
    for (size_t i = 0; i < imageState.amd.biosImages.size(); i++) {
        if (imageState.amd.biosImages[i].first >= base && imageState.amd.biosImages[i].first < end) {
            PSP_DECOMPRESSION_RECORD pspRecord = { };
            pspRecord.destination = imageState.amd.biosImages[i].second;
            model->addRecord(index, pspRecord);
            return;
        }
    }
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

// The range is the outermost volume with the DXE core
static void verifyPostIbbRange(ParserContext & context, const UModelIndex & root, PROTECTED_RANGE range)
{
    const TreeModel* model = context.model;
    const UModelIndex & dxeCore = context.imageState.dxeCore;
    if (!dxeCore.isValid()) {
        context.msgWarning(
            ProtectedRangeMessages::PostIbbWithoutDxeCore,
            UString("Can't determine DXE volume offset, post-IBB protected range hash can't be verified"), root);
        return;
    }
    const UModelIndex volume = model->findLastParentOfType(dxeCore, Types::Volume);
    if (!volume.isValid()) {
        context.msgWarning(
            ProtectedRangeMessages::PostIbbWithoutDxeVolume,
            UString("Can't determine DXE volume offset, post-IBB protected range hash can't be verified"), root);
        return;
    }
    range.Offset = model->base(volume);
    range.Size = model->fullSize(volume);
    if (!isRangeInImage(context, root, range, "Post-IBB"))
        return;
    const UINT8 result = verifyRange(context, range);
    if (result == IntegrityResults::NotVerified)
        context.msgWarning(ProtectedRangeMessages::PostIbbAlgorithmUnknown,
                           rangeText("Post-IBB", range)
                               + usprintf(" uses unknown hash algorithm %04Xh", range.AlgorithmId),
                           model->findByBase(range.Offset));
    if (result != IntegrityResults::Valid)
        context.msgError(ProtectedRangeMessages::PostIbbHashInvalid, rangeMismatchText("Post-IBB", range),
                         model->findByBase(range.Offset));
    keepRangeResult(context, root, range, IntegrityMechanisms::BootGuardPostIbb, result);
}

static void verifyMicrosoftRange(ParserContext & context, const UModelIndex & root, PROTECTED_RANGE range)
{
    placeRange(context, range);
    if (!isRangeInImage(context, root, range, "Microsoft PMDA"))
        return;
    const UINT8 result = verifyRange(context, range);
    if (result == IntegrityResults::NotVerified)
        context.msgWarning(ProtectedRangeMessages::MicrosoftAlgorithmUnknown,
                           rangeText("Microsoft PMDA", range)
                               + usprintf(" uses unknown hash algorithm %04Xh", range.AlgorithmId),
                           context.model->findByBase(range.Offset));
    if (result == IntegrityResults::Invalid)
        context.msgError(ProtectedRangeMessages::MicrosoftHashInvalid, rangeMismatchText("Microsoft PMDA", range),
                         context.model->findByBase(range.Offset));
    keepRangeResult(context, root, range, IntegrityMechanisms::MicrosoftPmda, result);
}

static void verifyInsydeRange(ParserContext & context, const UModelIndex & root, PROTECTED_RANGE range)
{
    placeRange(context, range);
    if (!isRangeInImage(context, root, range, "Insyde"))
        return;
    const UINT8 result = verifyRange(context, range);
    if (result == IntegrityResults::Invalid)
        context.msgError(ProtectedRangeMessages::InsydeHashInvalid, rangeMismatchText("Insyde", range),
                         context.model->findByBase(range.Offset));
    keepRangeResult(context, root, range, IntegrityMechanisms::Insyde, result);
}

// Verifies the ranges of one item, all of one type. Those of the IBB were verified before
static void verifyRangesOfItem(ParserContext & context, const UModelIndex & root,
                               const std::vector<PROTECTED_RANGE> & ranges)
{
    switch (ranges[0].Type) {
        case PROTECTED_RANGE_VENDOR_HASH_AMI_V1:
        case PROTECTED_RANGE_VENDOR_HASH_AMI_V2:
        case PROTECTED_RANGE_VENDOR_HASH_AMI_V3:  verifyAmiHashFile(context, root, ranges); return;
        case PROTECTED_RANGE_VENDOR_HASH_PHOENIX: verifyPhoenixHashFile(context, root, ranges); return;
    }
    for (size_t i = 0; i < ranges.size(); i++) {
        switch (ranges[i].Type) {
            case PROTECTED_RANGE_INTEL_BOOT_GUARD_POST_IBB:  verifyPostIbbRange(context, root, ranges[i]); break;
            case PROTECTED_RANGE_VENDOR_HASH_MICROSOFT_PMDA: verifyMicrosoftRange(context, root, ranges[i]); break;
            case PROTECTED_RANGE_VENDOR_HASH_INSYDE:         verifyInsydeRange(context, root, ranges[i]); break;
        }
    }
}

USTATUS FfsParser::checkProtectedRanges(const UModelIndex & index)
{
    // Sanity check
    if (!index.isValid())
        return U_INVALID_PARAMETER;

    // HP's ranges hold the whole BIOS, so they go first and leave the Boot Guard ones their own marking
    verifyHpRangeTables(*this, index);
    verifyPfrRootKeys(*this, index);
    verifyControllerManifests(*this, index);

    // Find BG-protected ranges and the IBB sets they belong to
    std::vector<UINT8> ibbSets;
    bool bgProtectedRangeFound = false;
    for (UINT32 i = 0; i < (UINT32)protectedRanges.size(); i++) {
        if (protectedRanges[i].Type == PROTECTED_RANGE_INTEL_BOOT_GUARD_IBB) {
            bgProtectedRangeFound = true;
            placeRange(*this, protectedRanges[i]);
            if (!isRangeInImage(*this, index, protectedRanges[i], "IBB")) {
                bgProtectedRangeFound = false;
                break;
            }
            if (std::find(ibbSets.begin(), ibbSets.end(), protectedRanges[i].IbbSet) == ibbSets.end())
                ibbSets.push_back(protectedRanges[i].IbbSet);
            markProtectedRange(index, protectedRanges[i]);
        }
    }

    // Calculate hashes of each IBB set
    for (size_t s = 0; bgProtectedRangeFound && s < ibbSets.size(); s++) {
        UByteArray ibbParts;
        for (UINT32 i = 0; i < (UINT32)protectedRanges.size(); i++) {
            if (protectedRanges[i].Type == PROTECTED_RANGE_INTEL_BOOT_GUARD_IBB
                && protectedRanges[i].IbbSet == ibbSets[s])
                ibbParts += openedImage.mid(protectedRanges[i].Offset, protectedRanges[i].Size);
        }
        const UString set = ibbSets.size() > 1 ? usprintf(" of set %u", ibbSets[s]) : UString();
        const UINT16 algorithms[] = { TCG_HASH_ALGORITHM_ID_SHA1, TCG_HASH_ALGORITHM_ID_SHA256,
                                      TCG_HASH_ALGORITHM_ID_SHA384, TCG_HASH_ALGORITHM_ID_SHA512,
                                      TCG_HASH_ALGORITHM_ID_SM3 };
        UString computedHashes;
        // A hash that differs makes the set invalid, one that matches valid; a set with hashes of unknown
        // algorithms only is not checked, and its record names the first hash's algorithm
        UINT8 result = IntegrityResults::NotVerified;
        UINT16 resultAlgorithm = TCG_HASH_ALGORITHM_ID_NULL;
        for (size_t i = 0; i < ibbHashes.size(); i++) {
            if (ibbHashes[i].IbbSet == ibbSets[s]) {
                resultAlgorithm = ibbHashes[i].AlgorithmId;
                break;
            }
        }
        for (UINT32 a = 0; a < sizeof(algorithms) / sizeof(algorithms[0]); a++) {
            const UByteArray computed = hashOf(algorithms[a], ibbParts);
            computedHashes += UString("Computed IBB hash")
                + set
                + " ("
                + hashTypeToUString(algorithms[a])
                + "): "
                + UString(computed.toHex().toUpper().constData())
                + "\n";

            // The ACM measures the IBB segments one after another, a hash that differs means a refused boot
            // once Boot Guard is enabled in the fuses
            for (size_t i = 0; i < ibbHashes.size(); i++) {
                if (ibbHashes[i].IbbSet != ibbSets[s] || ibbHashes[i].AlgorithmId != algorithms[a])
                    continue;
                if (ibbHashes[i].Hash != computed) {
                    msgError(ProtectedRangeMessages::IbbHashInvalid,
                             UString("Boot Guard IBB ")
                                 + hashTypeToUString(algorithms[a])
                                 + UString(" hash")
                                 + set
                                 + UString(" mismatch, opened image may refuse to boot"),
                             index);
                    if (result != IntegrityResults::Invalid) {
                        result = IntegrityResults::Invalid;
                        resultAlgorithm = algorithms[a];
                    }
                }
                else if (result == IntegrityResults::NotVerified) {
                    result = IntegrityResults::Valid;
                    resultAlgorithm = algorithms[a];
                }
            }
        }
        securityInfo += computedHashes + "\n";

        // The segments of the set are one check. A segment listed twice is hashed twice, but its bytes are
        // covered once
        const UINT32 group = ++integrityGroups;
        std::set<std::pair<UINT32, UINT32>> covered;
        for (UINT32 i = 0; i < (UINT32)protectedRanges.size(); i++) {
            if (protectedRanges[i].Type == PROTECTED_RANGE_INTEL_BOOT_GUARD_IBB
                && protectedRanges[i].IbbSet == ibbSets[s]
                && covered.insert(std::make_pair(protectedRanges[i].Offset, protectedRanges[i].Size)).second)
                addIntegrity(protectedRanges[i].Source, IntegrityMechanisms::BootGuardIbb, resultAlgorithm, result,
                             group, protectedRanges[i].Offset, protectedRanges[i].Size);
        }
    }

    // Verify the other ranges. Those of one item go together, as they can have one hash for all of them
    size_t verified = 0;
    while (verified < protectedRanges.size()) {
        const std::vector<PROTECTED_RANGE> ranges = rangesOfOneItem(protectedRanges, verified);
        verifyRangesOfItem(*this, index, ranges);
        verified += ranges.size();
    }

    return U_SUCCESS;
}

// Without an uncompressed volume top file, only the banks of an AMD image are mapped, and ranges given by address
// anywhere else can't be found. Those of Phoenix count from the start of their flash image, and the AMI v1 one is
// the DXE volume, so they need no addresses
void FfsParser::checkUnmappedProtectedRanges(const UModelIndex & index)
{
    std::vector<PROTECTED_RANGE> found;
    for (size_t i = 0; i < protectedRanges.size(); i++) {
        const UINT8 type = protectedRanges[i].Type;
        if (type == PROTECTED_RANGE_VENDOR_HASH_PHOENIX
            || type == PROTECTED_RANGE_VENDOR_HASH_AMI_V1
            || rangeAddressDiff(*this, protectedRanges[i]) < 0x100000000ULL)
            found.push_back(protectedRanges[i]);
    }
    if (found.size() != protectedRanges.size())
        msgWarning(
            ProtectedRangeMessages::WithoutVolumeTopFile,
            usprintf("Protected ranges given by address (%u) can't be verified, as no volume top file maps the "
                     "image",
                     (UINT32)(protectedRanges.size() - found.size())),
            index);
    protectedRanges.swap(found);
    checkProtectedRanges(index);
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


// Fills the gaps between the children of an item, which are in offset order, with raw area items or padding.
// Gap items go right before the child that follows them.
void FfsParser::parseGaps(const UModelIndex & index, const bool rawArea, const bool recursive)
{
    std::vector<UModelIndex> children;
    for (int i = 0; i < model->rowCount(index); i++)
        children.push_back(model->index(i, 0, index));
    const UINT32 headerSize = model->headerSize(index);
    const UINT32 bodyEnd = headerSize + model->bodySize(index);
    UINT32 covered = headerSize;
    for (size_t i = 0; i <= children.size(); i++) {
        const UINT32 next = i < children.size() ? model->offset(children[i]) : bodyEnd;
        if (next > covered) {
            const UModelIndex before = i < children.size() ? children[i] : UModelIndex();
            parseGap(index, covered - headerSize, next - covered, before, rawArea);
        }
        if (i < children.size()) {
            if (recursive)
                parseAmdRawAreas(*this, children[i]);
            covered = std::max(covered, next + model->fullSize(children[i]));
        }
    }
}

void FfsParser::parseGap(const UModelIndex & index, const UINT32 areaOffset, const UINT32 areaSize,
                         const UModelIndex & before, const bool rawArea)
{
    model->setInsertionPoint(before);
    if (!rawArea || U_STORES_NOT_FOUND == parseRawArea(index, areaOffset, areaSize)) {
        const UByteArray padding = model->body(index).mid(areaOffset, areaSize);
        if (rawArea)
            addRawAreaPadding(model->headerSize(index) + areaOffset, padding, index);
        else
            addPadding(model, model->headerSize(index) + areaOffset, padding, index);
    }
    model->setInsertionPoint(UModelIndex());
}

// Adds the bytes of a raw area that are in no item as padding. Between the items of an AMD image or of one of its
// directory regions they can hold PSP files no directory lists
void FfsParser::addRawAreaPadding(const UINT32 offset, const UByteArray & data, const UModelIndex & index)
{
    UINT32 covered = 0;
    if (isAmdContainer(*this, index) && model->type(index) != Types::PspFile) {
        PSP_FILE_ITEM file;
        while (pspNextUnlistedFile(data, offset, covered, file)) {
            if (file.offset > covered)
                addPadding(model, offset + covered, data.mid(covered, file.offset - covered), index);
            const UModelIndex fileIndex =
                model->addItem(offset + file.offset, Types::PspFile, file.subtype, file.name, UString(), file.info,
                               UByteArray(), data.mid(file.offset, file.size), UByteArray(), Fixed, index);
            pspParseFile(*this, data, file, fileIndex);
            covered = file.offset + file.size;
        }
    }
    if (covered < (UINT32)data.size())
        addPadding(model, offset + covered, data.mid(covered), index);
}
