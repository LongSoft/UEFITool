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

#include "descriptor.h"
#include "ffs.h"
#include "gbe.h"
#include "acpi.h"
#include "controllerfirmware.h"
#include "embeddeddata.h"
#include "formats/formats.h"
#include "formats/intel/intel_bios_info.h"
#include "guiddatabase.h"
#include "me.h"
#include "intel_fit.h"
#include "nvram.h"
#include "peimage.h"
#include "phoenixvolume.h"
#include "records.h"
#include "types.h"
#include "utility.h"
#include "vendordata.h"
#include "keydatabase.h"

#include "nvramparser.h"
#include "meparser.h"
#include "fitparser.h"

#include "crypto/sha1.h"
#include "crypto/sha2.h"
#include "crypto/sm3.h"

#include "parserinvariants.h"
#include "umemstream.h"
#include "kaitai/kaitaistream.h"
#include "generated/insyde_fdm.h"
#include "generated/dell_dvar.h"

// Constructor
FfsParser::FfsParser(TreeModel* treeModel)
    : ParserContext(treeModel),
      unpackedBlocks(0),
      nvramMeFitParsing(true),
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
    fitParser = new FitParser(treeModel, this);
    nvramParser = new NvramParser(treeModel, this);
    meParser = new MeParser(treeModel, this);
}

// Destructor
FfsParser::~FfsParser()
{
    delete nvramParser;
    delete meParser;
    delete fitParser;
}

// Obtain security info
UString FfsParser::getSecurityInfo() const
{
    return securityInfo;
}

std::vector<std::pair<UString, UByteArray>> FfsParser::getPublicKeys() const
{
    return fitParser->getPublicKeys();
}

// Malformed PSP tables can point at one another in loops and long chains, and nest PSP files in one another,
// while real AMD items are at most 7 levels deep, so directories and AMD items stop at 16 levels
#define AMD_MAX_NESTING_LEVEL 16

bool FfsParser::nestedTooDeep(const UModelIndex & index)
{
    int level = 0;
    for (UModelIndex current = index; current.isValid(); current = current.parent()) {
        if (++level > FFS_PARSER_MAX_NESTING_LEVEL) {
            msgWarning(ImageMessages::NestedTooDeep,
                       usprintf("Items are nested more than %d levels deep, contents are not parsed",
                                FFS_PARSER_MAX_NESTING_LEVEL),
                       index);
            return true;
        }
    }
    return false;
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
    protectedRanges.clear();
    hpRangeTables.clear();
    vendorChecks.clear();
    unpackedBlocks = 0;
    fspManifests.clear();
    controllerKeys.clear();
    signedEneControllers.clear();
    ibbHashes.clear();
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
        checkVendorData(root);
        verifyFormats(*this, root, false);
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
        checkFspManifests();
    }

    // The brute-force search goes before the info, so its finds get their offsets and addresses too. Data the
    // first pass failed on can still hold items, and an image with finds counts as parsed, as they are shown
    if (bruteForce && root.isValid()) {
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

    checkEneSignatures();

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

// ME region extracts and the engine's update images keep their partition table after the ROM bypass vector:
// 16 bytes of FFh or zeros, with any header checksum, or code before a header whose checksum holds. As in the
// partition table parser, the checksum covers the header length's bytes up to the end of the header
static bool isMeRegionFile(const UByteArray & data)
{
    FPT_HEADER header;
    if (!ByteReader(data).read(ME_ROM_BYPASS_VECTOR_SIZE, header) || header.Signature != FPT_HEADER_SIGNATURE)
        return false;
    const UByteArray vector = data.left(ME_ROM_BYPASS_VECTOR_SIZE);
    const UINT32 headerEnd = ME_ROM_BYPASS_VECTOR_SIZE + sizeof(FPT_HEADER);
    return vector == UByteArray(ME_ROM_BYPASS_VECTOR_SIZE, '\xFF')
        || vector == UByteArray(ME_ROM_BYPASS_VECTOR_SIZE, '\x00')
        || (header.HeaderLength >= sizeof(FPT_HEADER)
            && header.HeaderLength <= headerEnd
            && calculateChecksum8(
                   reinterpret_cast<const UINT8*>(data.constData()) + headerEnd - header.HeaderLength,
                   header.HeaderLength)
                == 0);
}

USTATUS FfsParser::parseImage(const UByteArray & buffer, const UINT32 localOffset, const UModelIndex & parent,
                              UModelIndex & index)
{
    // Try parsing as Intel image, once the image is in the tree its data can't be parsed as another image
    USTATUS result = parseIntelImage(buffer, localOffset, parent, index);
    if (U_SUCCESS != result && !index.isValid()) {
        // Try parsing as AMD image, then as an ME region or update image, then as generic UEFI image or file
        result = parseAMDImage(buffer, localOffset, parent, index);
        if (U_SUCCESS != result && !index.isValid() && isMeRegionFile(buffer))
            result = parseMeRegion(buffer, localOffset, parent, index);
        if (U_SUCCESS != result && !index.isValid())
            result = meParser->parseMeUpdateImage(buffer, localOffset, parent, index);
        if (U_SUCCESS != result && !index.isValid())
            result = parseCpdFile(buffer, localOffset, parent, index);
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

// UEFI RSA2048/SHA256 certificates and AMI key files keep a 256-byte big-endian modulus and no exponent, which
// is 65537. The parsers only compare such keys with the leaked ones: anyone can sign firmware with a leaked key
static UByteArray rsa2048PublicKeyPem(const UINT8* modulus)
{
    const std::string bigEndian(reinterpret_cast<const char*>(modulus), 256);
    return rsaPublicKeyPem(std::string(bigEndian.rbegin(), bigEndian.rend()), 65537);
}

// A CSE manifest header ends with its RSA key and signature: the little-endian modulus, a 32-bit exponent and
// the signature. The modulus size comes from the image, so keys longer than 4096 bits aren't built
static UByteArray cpdManifestPublicKeyPem(const UByteArray & manifest)
{
    const ByteReader reader(manifest);
    CPD_MANIFEST_HEADER header;
    if (!reader.read(0, header) || header.HeaderId != ME_MANIFEST_HEADER_ID || header.ExponentSize != 1)
        return UByteArray();
    const UINT64 modulusSize = (UINT64)header.ModulusSize * sizeof(UINT32);
    const UINT64 keyEnd = sizeof(CPD_MANIFEST_HEADER) + 2 * modulusSize + sizeof(UINT32);
    UINT32 exponent = 0;
    if (modulusSize == 0
        || modulusSize > 512
        || keyEnd > (UINT64)header.HeaderLength * sizeof(UINT32)
        || !reader.read(sizeof(CPD_MANIFEST_HEADER) + modulusSize, exponent))
        return UByteArray();
    return rsaPublicKeyPem(std::string(manifest.constData() + sizeof(CPD_MANIFEST_HEADER), (size_t)modulusSize),
                           exponent);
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
        UByteArray header = capsule.left(capsuleHeaderSize);
        UByteArray body = capsule.mid(capsuleHeaderSize);
        UString name("UEFI capsule");
        UString info = UString("Capsule GUID: ")
            + guidToUString(capsuleHeader.CapsuleGuid, false)
            + usprintf("\nImage size: %Xh (%u)\nFlags: %08Xh", capsuleHeader.CapsuleImageSize - capsuleHeaderSize,
                       capsuleHeader.CapsuleImageSize - capsuleHeaderSize, capsuleHeader.Flags);

        // Add tree item
        index = model->addItem(localOffset, Types::Capsule, Subtypes::UefiCapsule, name, UString(), info, header,
                               body, UByteArray(), Fixed, parent);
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
            info += UString("\nSigning key is leaked: ") + leakedSigningKey;
        if (!leakedRootKey.isEmpty())
            info += UString("\nRoot key is leaked: ") + leakedRootKey;

        // Add tree item
        index = model->addItem(localOffset, Types::Capsule,
                               signedCapsule ? Subtypes::AptioSignedCapsule : Subtypes::AptioUnsignedCapsule, name,
                               UString(), info, header, body, UByteArray(), Fixed, parent);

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
    }

    // Capsule present
    if (capsuleHeaderSize > 0) {
        UModelIndex imageIndex;

        // Try parsing as some image
        return parseImage(capsule.mid(capsuleHeaderSize), capsuleHeaderSize, index, imageIndex);
    }

    return U_ITEM_NOT_FOUND;
}

// Tiger Lake and later ME regions start with an IFWI 1.7 layout. Tried after IFWI 1.6, as MeParser does: both
// keep an FPT at the start of their data partition
static bool isIfwi17MeRegion(const UByteArray & region)
{
    const ByteReader reader(region);
    IFWI_16_LAYOUT_HEADER header16;
    IFWI_17_LAYOUT_HEADER header17;
    UINT32 signature = 0;
    if (reader.read(0, header16)
        && reader.read(header16.DataPartition.Offset, signature)
        && signature == FPT_HEADER_SIGNATURE)
        return false;
    return reader.read(0, header17)
        && reader.read(header17.DataPartition.Offset, signature)
        && signature == FPT_HEADER_SIGNATURE;
}

// Strings in ACPI headers and $IMD directories are fixed-size fields padded with spaces or zeros, so they end at
// the first zero and lose trailing spaces, and a byte that isn't printable is shown as a dot
static UString paddedString(const CHAR8* chars, const UINT32 size)
{
    std::string str;
    for (UINT32 i = 0; i < size && chars[i] != 0; i++)
        str += (chars[i] >= 0x20 && chars[i] < 0x7F) ? chars[i] : '.';
    str.erase(str.find_last_not_of(' ') + 1);
    return UString(str.c_str());
}

// Region 2 holds an $IMD image directory instead of ME firmware on server flash without a PCH. The directory's
// CRC-32 tells it from data that only starts with the signature
static bool isImdRegion(const UByteArray & region)
{
    IMD_HEADER header;
    if (!ByteReader(region).read(0, header)
        || header.Signature != IMD_SIGNATURE
        || header.Size < sizeof(IMD_HEADER)
        || header.Size > (UINT32)region.size())
        return false;
    const Bytef* bytes = reinterpret_cast<const Bytef*>(region.constData());
    uLong crc = crc32(0, bytes, offsetof(IMD_HEADER, Crc32));
    crc = crc32(crc, bytes + sizeof(IMD_HEADER), header.Size - sizeof(IMD_HEADER));
    return (UINT32)crc == header.Crc32;
}

// Region 10 holds the Innovation Engine on servers, and on Lunar Lake and later the OSSE: an IFWI 1.7 layout
// whose data partition is empty and whose boot partitions start with a BPDT
static bool isOsseRegion(const UByteArray & region)
{
    const ByteReader reader(region);
    IFWI_17_LAYOUT_HEADER header;
    UINT32 signature = 0;
    return reader.read(0, header)
        && reader.read(header.BootPartition[0].Offset, signature)
        && (signature == BPDT_GREEN_SIGNATURE || signature == BPDT_YELLOW_SIGNATURE);
}

// A flash master's read and write access bits, or "erased" for a master left erased, whose bits would read as
// access to every region. Legacy masters keep the bits in bytes 2 and 3, later ones in bits 8 to 31
static UString masterAccess(const UINT32 master, const UINT8 descriptorVersion)
{
    if (master == FLASH_DESCRIPTOR_MAP_ERASED)
        return UString("erased");
    if (descriptorVersion == 1)
        return usprintf("%02Xh %02Xh", (master >> 16) & 0xFF, master >> 24);
    return usprintf("%03Xh %03Xh", (master >> 8) & 0xFFF, master >> 20);
}

// The sizes of the blocks a top swap exchanges are powers of two
#define TOP_SWAP_MIN_SIZE 0x10000U
#define TOP_SWAP_MAX_SIZE 0x800000U

// Where a strap layout, told by the count of its straps, keeps the size of the blocks a top swap exchanges: the
// offset of the strap from the first one, the lowest bit and the mask of the value, and the highest valid value.
// The size is 64 KB shifted left by the value
struct TopSwapStrap {
    UINT8 count;
    UINT16 offset;
    UINT8 shift;
    UINT8 mask;
    UINT8 maxValue;
    UINT16 family; // Two layouts of 90 straps differ in bits 9:8 of the second strap, zero for any other count
};

// clang-format off
static const TopSwapStrap topSwapStraps[] = {
    {  11, 0x008,  0, 3, 2, 0 },     {  14, 0x008,  0, 3, 2, 0 },     {  16, 0x000, 29, 3, 2, 0 },
    {  18, 0x000, 29, 3, 2, 0 },     {  19, 0x008,  4, 7, 7, 0 },     {  21, 0x000, 29, 7, 4, 0 },
    {  23, 0x008,  4, 7, 7, 0 },     {  42, 0x040,  4, 7, 7, 0 },     {  66, 0x0F0,  4, 7, 7, 0 },
    {  69, 0x038,  4, 7, 7, 0 },     {  70, 0x04C,  4, 7, 7, 0 },     {  74, 0x040,  4, 7, 7, 0 },
    {  80, 0x060,  4, 7, 7, 0 },     {  88, 0x148,  4, 7, 7, 0 },     {  90, 0x148,  4, 7, 7, 0x100 },
    {  90, 0x038,  4, 7, 7, 0x200 }, { 101, 0x044,  4, 7, 7, 0 },     { 115, 0x068,  4, 7, 7, 0 },
    { 120, 0x178,  4, 7, 7, 0 },     { 126, 0x13C,  4, 7, 7, 0 },     { 130, 0x0F8,  4, 7, 7, 0 },
    { 139, 0x214,  4, 7, 7, 0 },     { 154, 0x1D0,  4, 7, 7, 0 },     { 179, 0x150,  4, 7, 7, 0 },
};
// Descriptors with 179 chipset straps keep the size for the processor in a strap of its own
static const TopSwapStrap processorTopSwapStrap = { 179, 0x070, 4, 7, 7, 0 };
// clang-format on

static UString topSwapSizeToUString(const UINT32 size)
{
    return size < 0x100000 ? usprintf("%u KB", size / 0x400) : usprintf("%u MB", size / 0x100000);
}

// The block size a strap states, 0 for a reserved value
static UINT32 topSwapSize(const TopSwapStrap & layout, const UINT32 strap)
{
    const UINT32 value = (strap >> layout.shift) & layout.mask;
    return value > layout.maxValue ? 0 : TOP_SWAP_MIN_SIZE << value;
}

static UString topSwapLine(const char* lineName, const TopSwapStrap & layout, const char* strapName,
                           const UINT32 strap)
{
    const UINT32 size = topSwapSize(layout, strap);
    return usprintf("\n%s: ", lineName)
        + (size ? topSwapSizeToUString(size)
                : usprintf("reserved value %u", (strap >> layout.shift) & layout.mask))
        + usprintf("\n  %s strap %Xh: %08Xh", strapName, layout.offset, strap);
}

// Reads the strap of a layout from the straps at strapsOffset, which all lie in the 4 KB of the descriptor
static bool readTopSwapStrap(const ByteReader & reader, const UINT32 strapsOffset, const TopSwapStrap & layout,
                             UINT32 & strap)
{
    const UINT32 offset = strapsOffset + layout.offset;
    return offset + sizeof(strap) <= FLASH_DESCRIPTOR_SIZE && reader.read(offset, strap);
}

// The top swap block size lines of a descriptor, each with its strap below, empty when the layout of its straps
// isn't known. The size is the one the processor starts by after a swap, or 0 when the straps state none
static UString topSwapInfo(const ByteReader & reader, const FLASH_DESCRIPTOR_MAP & descriptorMap, UINT32 & size)
{
    UString info;
    size = 0;
    UINT32 strap = 0;
    const UINT32 processorStraps = (UINT32)descriptorMap.ProcStrapsBase * 0x10;
    if (descriptorMap.NumberOfPchStraps == processorTopSwapStrap.count
        && processorTopSwapStrap.offset < descriptorMap.NumberOfProcStraps * sizeof(UINT32)
        && readTopSwapStrap(reader, processorStraps, processorTopSwapStrap, strap)) {
        size = topSwapSize(processorTopSwapStrap, strap);
        info += topSwapLine("Top swap block size", processorTopSwapStrap, "Processor", strap);
    }

    const UINT32 pchStraps = (UINT32)descriptorMap.PchStrapsBase * 0x10;
    UINT32 secondStrap = 0;
    (void)reader.read(pchStraps + sizeof(UINT32), secondStrap);
    for (size_t i = 0; i < sizeof(topSwapStraps) / sizeof(topSwapStraps[0]); i++) {
        const TopSwapStrap & layout = topSwapStraps[i];
        if (layout.count == descriptorMap.NumberOfPchStraps
            && (layout.family == 0 || layout.family == (secondStrap & 0x300))
            && readTopSwapStrap(reader, pchStraps, layout, strap)) {
            const bool chipsetOnly = layout.count == processorTopSwapStrap.count;
            if (!chipsetOnly)
                size = topSwapSize(layout, strap);
            info += topSwapLine(chipsetOnly ? "Chipset top swap block size" : "Top swap block size", layout, "PCH",
                                strap);
        }
    }
    return info;
}

// The distance from the end of the BIOS region to a copy of its reset vector, when a swap of blocks of the given
// size leads to an erased reset vector instead. 0 when the size is right, or when there is no copy to tell by
static UINT32 misplacedTopSwapCopy(const UByteArray & bios, const UINT32 size)
{
    const UINT32 vectorSize = 16;
    const UINT32 biosSize = (UINT32)bios.size();
    if (size == 0 || biosSize < 2 * (UINT64)size)
        return 0;

    // The processor starts with a jump, alone or after two bytes of other instructions
    const UByteArray vector = bios.right(vectorSize);
    const UINT8 first = (UINT8)vector[0];
    const UINT8 third = (UINT8)vector[2];
    if (first != 0xE9 && first != 0xEA && first != 0xEB && third != 0xE9 && third != 0xEA && third != 0xEB)
        return 0;

    if (bios.mid(biosSize - size - vectorSize, vectorSize) != UByteArray(vectorSize, '\xFF'))
        return 0;
    for (UINT32 other = TOP_SWAP_MIN_SIZE; other <= TOP_SWAP_MAX_SIZE && 2 * (UINT64)other <= biosSize;
         other *= 2) {
        if (bios.mid(biosSize - other - vectorSize, vectorSize) == vector)
            return other;
    }
    return 0;
}

USTATUS FfsParser::parseIntelImage(const UByteArray & intelImage, const UINT32 localOffset,
                                   const UModelIndex & parent, UModelIndex & index)
{
    // Check for buffer size to be greater or equal to descriptor region size
    if (intelImage.size() < FLASH_DESCRIPTOR_SIZE) {
        msgError(IntelImageMessages::TooSmall,
                 usprintf("Input file is smaller than minimum descriptor size of %Xh (%u) bytes",
                          FLASH_DESCRIPTOR_SIZE, FLASH_DESCRIPTOR_SIZE));
        return U_ITEM_NOT_FOUND;
    }

    // Store the beginning of descriptor as descriptor base address
    const ByteReader reader(intelImage);
    FLASH_DESCRIPTOR_HEADER descriptor;
    if (!reader.read(0, descriptor)) {
        return U_ITEM_NOT_FOUND;
    }

    // Check descriptor signature. ICH8 to ICH10 put it at the start, with the map right after it and no reserved
    // vector; every other base in the descriptor counts from the start of the flash either way
    UINT32 descriptorMapOffset = sizeof(FLASH_DESCRIPTOR_HEADER);
    UINT32 ichSignature = 0;
    if (descriptor.Signature != FLASH_DESCRIPTOR_SIGNATURE) {
        if (!reader.read(0, ichSignature) || ichSignature != FLASH_DESCRIPTOR_SIGNATURE)
            return U_ITEM_NOT_FOUND;
        descriptorMapOffset = sizeof(UINT32);
    }

    // Parse descriptor map
    FLASH_DESCRIPTOR_MAP descriptorMap;
    FLASH_DESCRIPTOR_UPPER_MAP upperMap;
    if (!reader.read(descriptorMapOffset, descriptorMap)
        || !reader.read(FLASH_DESCRIPTOR_UPPER_MAP_BASE, upperMap)) {
        return U_INVALID_FLASH_DESCRIPTOR;
    }

    // Check sanity of base values
    if (descriptorMap.MasterBase > FLASH_DESCRIPTOR_MAX_BASE
        || descriptorMap.MasterBase == descriptorMap.RegionBase
        || descriptorMap.MasterBase == descriptorMap.ComponentBase) {
        msgError(IntelImageMessages::MasterBaseInvalid,
                 usprintf("Invalid descriptor master base %02Xh", descriptorMap.MasterBase));
        return U_INVALID_FLASH_DESCRIPTOR;
    }
    if (descriptorMap.RegionBase > FLASH_DESCRIPTOR_MAX_BASE
        || descriptorMap.RegionBase == descriptorMap.ComponentBase) {
        msgError(IntelImageMessages::RegionBaseInvalid,
                 usprintf("Invalid descriptor region base %02Xh", descriptorMap.RegionBase));
        return U_INVALID_FLASH_DESCRIPTOR;
    }
    if (descriptorMap.ComponentBase > FLASH_DESCRIPTOR_MAX_BASE) {
        msgError(IntelImageMessages::ComponentBaseInvalid,
                 usprintf("Invalid descriptor component base %02Xh", descriptorMap.ComponentBase));
        return U_INVALID_FLASH_DESCRIPTOR;
    }

    // The bases of descriptor sections count 16-byte units
    const UINT32 regionSectionOffset = (UINT32)descriptorMap.RegionBase * 0x10;
    FLASH_DESCRIPTOR_REGION_SECTION regionSection;
    FLASH_DESCRIPTOR_COMPONENT_SECTION componentSection;
    if (!reader.read(regionSectionOffset, regionSection)
        || !reader.read((UINT32)descriptorMap.ComponentBase * 0x10, componentSection)) {
        return U_INVALID_FLASH_DESCRIPTOR;
    }

    // Legacy descriptors hardcode a read clock of zero, and put masters 20h after the regions, room for 8 entries.
    // Alder Lake and later zero the read clock too, but their masters leave room for 16 region entries
    UINT8 descriptorVersion = 1;
    if (componentSection.FlashParameters.ReadClockFrequency != 0
        || (descriptorMap.MasterBase > descriptorMap.RegionBase
            && (UINT32)(descriptorMap.MasterBase - descriptorMap.RegionBase) * 0x10 >= 16 * sizeof(UINT32)))
        descriptorVersion = 2;

    // Takes a region's data from the image. One of two flash chips, or a dump cut short, holds only a part of the
    // regions, so the part of one that is there stays, and one wholly past the end of the image is left out
    auto takeRegion = [&](REGION_INFO & region) -> bool {
        const UINT32 imageSize = (UINT32)intelImage.size();
        if (region.offset + region.length > imageSize) {
            msgWarning(
                IntelImageMessages::RegionOutsideImage,
                itemSubtypeToUString(Types::Region, region.type)
                    + UString(region.offset >= imageSize ? " region is located outside of the opened image"
                                                         : " region goes on behind the end of the opened image")
                    + UString(
                        ". If your system uses dual-chip storage, please append another part to the opened image"),
                index);
            imageState.intelImageIsCut = true;
            if (region.offset >= imageSize)
                return false;
            region.missing = region.offset + region.length - imageSize;
            region.length -= region.missing;
        }
        region.data = intelImage.mid(region.offset, region.length);
        return true;
    };

    // Regions
    std::vector<REGION_INFO> regions;

    // ME region
    REGION_INFO me;
    UINT32 meEnd = 0;
    me.type = Subtypes::MeRegion;
    me.offset = 0;
    me.length = 0;
    // A limit below the base marks an unused region. Its size would wrap around, and
    // the region's end would come before its start, so that padding after it covered the region itself.
    if (regionSection.MeLimit && regionSection.MeLimit >= regionSection.MeBase) {
        me.offset = calculateRegionOffset(regionSection.MeBase);
        me.length = calculateRegionSize(regionSection.MeBase, regionSection.MeLimit);
        meEnd = me.offset + me.length;
        if (takeRegion(me)) {
            if (isImdRegion(me.data))
                me.type = Subtypes::ImdRegion;
            regions.push_back(me);
        }
    }

    // BIOS region
    bool biosRegionEmpty = false;
    UINT64 flashEnd = 0;
    if (regionSection.BiosLimit && regionSection.BiosLimit >= regionSection.BiosBase) {
        REGION_INFO bios;
        bios.type = Subtypes::BiosRegion;
        bios.offset = calculateRegionOffset(regionSection.BiosBase);
        bios.length = calculateRegionSize(regionSection.BiosBase, regionSection.BiosLimit);

        // Gigabyte's descriptor gives the BIOS region the whole flash, and it starts where the ME region ends
        if (bios.offset == 0 && bios.length == (UINT32)intelImage.size()) {
            if (!me.offset) {
                msgWarning(IntelImageMessages::GigabyteBiosRegionUnknown,
                           UString("Can't determine BIOS region start from Gigabyte-specific descriptor"));
                return U_INVALID_FLASH_DESCRIPTOR;
            }
            bios.offset = std::min(meEnd, (UINT32)intelImage.size());
            bios.length = (UINT32)intelImage.size() - bios.offset;
        }

        biosRegionEmpty = bios.length == 0;
        flashEnd = (UINT64)bios.offset + bios.length;
        if (!biosRegionEmpty && takeRegion(bios))
            regions.push_back(bios);
    }
    else {
        msgError(IntelImageMessages::BiosRegionMissing,
                 UString("Descriptor parsing failed, BIOS region not found in descriptor"));
        return U_INVALID_FLASH_DESCRIPTOR;
    }

    // Add all other regions
    for (UINT8 i = Subtypes::GbeRegion; i <= Subtypes::PttRegion; i++) {
        if (descriptorVersion == 1 && i == Subtypes::MicrocodeRegion)
            break; // Do not parse Microcode and other following regions for legacy descriptors

        // The section holds a base and a limit for each region type
        UINT16 regionBase = 0;
        UINT16 regionLimit = 0;
        if (!reader.read(regionSectionOffset + 4 * i, regionBase)
            || !reader.read(regionSectionOffset + 4 * i + 2, regionLimit)) {
            return U_INVALID_FLASH_DESCRIPTOR;
        }
        if (regionLimit && regionLimit >= regionBase && !(regionBase == 0xFFFF && regionLimit == 0xFFFF)) {
            REGION_INFO region;
            region.type = i;
            region.offset = calculateRegionOffset(regionBase);
            region.length = calculateRegionSize(regionBase, regionLimit);
            if (region.length != 0 && takeRegion(region)) {
                if (region.type == Subtypes::IeRegion && isOsseRegion(region.data))
                    region.type = Subtypes::OsseRegion;
                regions.push_back(region);
            }
        }
    }

    // Sort regions in ascending order
    std::sort(regions.begin(), regions.end());

    // Region 0 is the descriptor region: 16 KB from Meteor Lake on, with the descriptor, its backup copy and spare
    // space, and 64 KB on some server boards. Older descriptors leave the entry zero for 4 KB
    UINT32 descriptorRegionSize = FLASH_DESCRIPTOR_SIZE;
    const UINT32 descriptorEntrySize = calculateRegionSize(0, regionSection.DescriptorLimit);
    const UINT32 firstRegionOffset = regions.empty() ? (UINT32)intelImage.size() : regions.front().offset;
    if (regionSection.DescriptorBase == 0
        && descriptorEntrySize > descriptorRegionSize
        && descriptorEntrySize <= firstRegionOffset)
        descriptorRegionSize = descriptorEntrySize;

    // The 16 KB layout names regions 9 and 10 padding and ESE recovery boot. Lunar Lake and later keep the OSSE
    // in region 10 instead, which its contents tell
    const bool resilientLayout =
        descriptorVersion == 2 && descriptorRegionSize == FLASH_DESCRIPTOR_RESILIENT_REGION_SIZE;
    bool osseRegionFound = false;
    for (size_t i = 0; i < regions.size(); i++) {
        if (regions[i].type == Subtypes::OsseRegion)
            osseRegionFound = true;
        else if (resilientLayout && regions[i].type == Subtypes::DevExp2Region)
            regions[i].type = Subtypes::PaddingRegion;
        else if (resilientLayout && regions[i].type == Subtypes::IeRegion)
            regions[i].type = Subtypes::EseRegion;
    }

    // Check for intersections and paddings between regions
    REGION_INFO region;
    // Check intersection with the descriptor
    if (firstRegionOffset < descriptorRegionSize) {
        msgError(IntelImageMessages::RegionOverlapsDescriptor,
                 itemSubtypeToUString(Types::Region, regions.front().type)
                     + UString(" region has intersection with flash descriptor"),
                 index);
        return U_INVALID_FLASH_DESCRIPTOR;
    }
    // Check for padding between descriptor and the first region
    else if (firstRegionOffset > descriptorRegionSize) {
        region.offset = descriptorRegionSize;
        region.length = firstRegionOffset - descriptorRegionSize;
        region.data = intelImage.mid(region.offset, region.length);
        region.type = getPaddingType(region.data);
        regions.insert(regions.begin(), region);
    }
    // Check for intersections/paddings between regions
    for (size_t i = 1; i < regions.size(); i++) {
        UINT32 previousRegionEnd = regions[i - 1].offset + regions[i - 1].length;
        // Check for intersection with previous region
        if (regions[i].offset < previousRegionEnd) {
            msgError(IntelImageMessages::RegionsOverlap,
                     itemSubtypeToUString(Types::Region, regions[i].type)
                         + UString(" region has intersection with ")
                         + itemSubtypeToUString(Types::Region, regions[i - 1].type)
                         + UString(" region"),
                     index);
            return U_INVALID_FLASH_DESCRIPTOR;
        }
        // Check for padding between current and previous regions
        else if (regions[i].offset > previousRegionEnd) {
            region.offset = previousRegionEnd;
            region.length = regions[i].offset - previousRegionEnd;
            region.data = intelImage.mid(region.offset, region.length);
            region.type = getPaddingType(region.data);
            std::vector<REGION_INFO>::iterator iter = regions.begin();
            std::advance(iter, i);
            regions.insert(iter, region);
        }
    }
    // Check for padding after the last region
    if (!regions.empty()
        && (UINT64)regions.back().offset + (UINT64)regions.back().length < (UINT64)intelImage.size()) {
        region.offset = regions.back().offset + regions.back().length;
        region.length = (UINT32)(intelImage.size() - region.offset);
        region.data = intelImage.mid(region.offset, region.length);
        region.type = getPaddingType(region.data);
        regions.push_back(region);
    }

    // Region map is consistent

    // Intel image
    UString name("Intel image");
    // Counts are zero-based in storage. Skylake and later reserve the region count and keep it zero
    UString info = usprintf("Flash chips: %u", descriptorMap.NumberOfFlashChips + 1);
    if (descriptorVersion == 1)
        info += usprintf("\nRegions: %u", descriptorMap.NumberOfRegions + 1);
    info += usprintf("\nMasters: %u", descriptorMap.NumberOfMasters + 1);
    info += usprintf("\nPCH straps: %u", descriptorMap.NumberOfPchStraps);

    // Tiger Lake and later keep the CPU straps after the MIP table, with their offset from it and their count in
    // FLMAP2. Nothing in the descriptor marks that form: an IFWI 1.7 ME region and the bits it reserves tell it
    // from the older strap base and count, which Meteor Lake S and some servers keep
    UINT32 flmap2 = 0;
    if (!reader.read(descriptorMapOffset + 2 * sizeof(UINT32), flmap2)) {
        return U_INVALID_FLASH_DESCRIPTOR;
    }
    const UINT32 cpuStraps = (flmap2 >> FLASH_DESCRIPTOR_CPU_STRAPS_COUNT_SHIFT) & 0xFF;
    if (descriptorVersion == 2
        && cpuStraps != 0
        && (flmap2 & FLASH_DESCRIPTOR_CPU_STRAPS_RESERVED) == 0
        && upperMap.MipTableBase != 0
        && upperMap.MipTableBase != 0xFF
        && isIfwi17MeRegion(me.data)) {
        const UINT32 cpuStrapsOffset =
            ((UINT32)upperMap.MipTableBase << 4) + (flmap2 & FLASH_DESCRIPTOR_CPU_STRAPS_OFFSET_MASK);
        info += usprintf("\nCPU straps: %u at %Xh", cpuStraps, cpuStrapsOffset + localOffset);
    }
    else if (flmap2 == FLASH_DESCRIPTOR_MAP_ERASED) {
        // Descriptors without processor straps, such as some server ones, leave FLMAP2 erased, and its count
        // would read as 255 straps
        info += UString("\nPROC straps: none");
    }
    else {
        info += usprintf("\nPROC straps: %u", descriptorMap.NumberOfProcStraps);
    }

    // Set image base
    imageState.imageBase = model->base(parent) + localOffset;
    if (flashEnd > (UINT64)intelImage.size())
        imageState.cutFlashEnd = imageState.imageBase + flashEnd;

    // Add Intel image tree item
    index = model->addItem(localOffset, Types::Image, Subtypes::IntelImage, name, UString(), info, UByteArray(),
                           intelImage, UByteArray(), Fixed, parent);
    // Only the Gigabyte layout can leave the BIOS region no bytes, when the ME region ends at the end of the image
    if (biosRegionEmpty)
        msgWarning(
            IntelImageMessages::GigabyteBiosRegionEmpty,
            UString("BIOS region is empty, as the Gigabyte-specific descriptor puts it after the ME region, "
                    "which ends at the end of the image"),
            index);

    // Descriptor
    // Get descriptor info
    UByteArray body = intelImage.left(descriptorRegionSize);
    name = UString("Descriptor region");
    const UINT8* reserved = descriptor.ReservedVector;
    if (descriptorMapOffset != sizeof(FLASH_DESCRIPTOR_HEADER)) {
        info = UString("Signature at 0h, ICH8 to ICH10 layout");
    }
    else {
        // From Skylake on these 16 bytes are the EC region pointer
        info = descriptorVersion == 1 ? UString("Reserved vector:") : UString("EC region pointer:");
        info += usprintf("\n%02X %02X %02X %02X %02X %02X %02X %02X\n"
                         "%02X %02X %02X %02X %02X %02X %02X %02X",
                         reserved[0], reserved[1], reserved[2], reserved[3], reserved[4], reserved[5], reserved[6],
                         reserved[7], reserved[8], reserved[9], reserved[10], reserved[11], reserved[12],
                         reserved[13], reserved[14], reserved[15]);
    }

    // Add offsets of actual regions
    for (size_t i = 0; i < regions.size(); i++) {
        if (regions[i].type != Subtypes::ZeroPadding
            && regions[i].type != Subtypes::OnePadding
            && regions[i].type != Subtypes::DataPadding)
            info += "\n"
                + itemSubtypeToUString(Types::Region, regions[i].type)
                + usprintf(" region offset: %Xh", regions[i].offset + localOffset);
    }

    // ICH8 to ICH10 have no strap for it
    if (descriptorMapOffset != sizeof(FLASH_DESCRIPTOR_HEADER)) {
        info += UString("\nTop swap block size: 64 KB, fixed by the chipset");
    }
    else {
        UINT32 topSwapBlockSize = 0;
        info += topSwapInfo(reader, descriptorMap, topSwapBlockSize);
        for (size_t i = 0; i < regions.size(); i++) {
            const UINT32 copy = regions[i].type == Subtypes::BiosRegion
                ? misplacedTopSwapCopy(regions[i].data, topSwapBlockSize)
                : 0;
            if (copy)
                msgWarning(IntelImageMessages::TopSwapBlockEmpty,
                           UString("The top swap block size of ")
                               + topSwapSizeToUString(topSwapBlockSize)
                               + UString(" leads to an empty block, the copy of the startup code is ")
                               + topSwapSizeToUString(copy)
                               + UString(" below the end of the BIOS region"),
                           index);
        }
    }

    // The 16 KB descriptor region keeps a backup copy of the descriptor after it, for the platform to recover
    // from. A copy that differs is worth a warning: an edit made to one of them only
    FLASH_DESCRIPTOR_HEADER backupHeader;
    if (descriptorRegionSize >= 2 * FLASH_DESCRIPTOR_SIZE
        && reader.read(FLASH_DESCRIPTOR_SIZE, backupHeader)
        && backupHeader.Signature == FLASH_DESCRIPTOR_SIGNATURE) {
        const bool identical =
            intelImage.mid(FLASH_DESCRIPTOR_SIZE, FLASH_DESCRIPTOR_SIZE) == intelImage.left(FLASH_DESCRIPTOR_SIZE);
        info += usprintf("\nBackup copy at %Xh: %s", FLASH_DESCRIPTOR_SIZE + localOffset,
                         identical ? "identical" : "differs");
        if (!identical) {
            msgError(IntelImageMessages::BackupCopyDiffers,
                     usprintf("Descriptor backup copy at %Xh differs from the descriptor",
                              FLASH_DESCRIPTOR_SIZE + localOffset),
                     index);
        }
    }

    // The 16 KB layout hashes the descriptor with SHA-256, over its dwords byte-swapped and with the hash field
    // set to FFh, and stores the hash byte-reversed. A zero field means the descriptor isn't hashed
    if (resilientLayout) {
        UByteArray hashed(FLASH_DESCRIPTOR_SIZE, '\xFF');
        for (UINT32 i = 0; i < FLASH_DESCRIPTOR_SIZE; i++) {
            if (i < FLASH_DESCRIPTOR_HASH_OFFSET || i >= FLASH_DESCRIPTOR_HASH_OFFSET + FLASH_DESCRIPTOR_HASH_SIZE)
                hashed[i ^ 3] = intelImage[i];
        }
        UINT8 hash[SHA256_HASH_SIZE];
        sha256(hashed.constData(), hashed.size(), hash);
        UByteArray expectedHash(FLASH_DESCRIPTOR_HASH_SIZE, '\x00');
        for (UINT32 i = 0; i < FLASH_DESCRIPTOR_HASH_SIZE; i++)
            expectedHash[i] = (char)hash[FLASH_DESCRIPTOR_HASH_SIZE - 1 - i];
        UByteArray storedHash = intelImage.mid(FLASH_DESCRIPTOR_HASH_OFFSET, FLASH_DESCRIPTOR_HASH_SIZE);
        if (storedHash == UByteArray(FLASH_DESCRIPTOR_HASH_SIZE, '\x00')) {
            info += UString("\nDescriptor hash: not set");
        }
        else if (storedHash == expectedHash) {
            info += UString("\nDescriptor hash: ") + UString(storedHash.toHex().constData()) + UString(", valid");
        }
        else {
            info += UString("\nDescriptor hash: ")
                + UString(storedHash.toHex().constData())
                + UString(", invalid, should be ")
                + UString(expectedHash.toHex().constData());
            msgError(IntelImageMessages::HashInvalid,
                     usprintf("Descriptor hash at %Xh doesn't match the descriptor",
                              FLASH_DESCRIPTOR_HASH_OFFSET + localOffset),
                     index);
        }

        // A signed manifest at 800h lets the platform verify the descriptor, when the image enables that
        UINT32 recoveryPolicy = 0;
        CPD_MANIFEST_HEADER fdvManifest;
        if (!reader.read(FLASH_DESCRIPTOR_RECOVERY_POLICY_OFFSET, recoveryPolicy)
            || !reader.read(FLASH_DESCRIPTOR_FDV_MANIFEST_OFFSET, fdvManifest)) {
            return U_INVALID_FLASH_DESCRIPTOR;
        }
        info += usprintf("\nRecovery policy: %08Xh", recoveryPolicy);
        info += usprintf("\nFDV manifest: %s", fdvManifest.HeaderId == ME_MANIFEST_HEADER_ID ? "present" : "none");
    }

    // Region access settings
    if (descriptorVersion == 1) {
        FLASH_DESCRIPTOR_MASTER_SECTION masterSection;
        std::vector<UINT32> masters;
        if (!reader.read((UINT32)descriptorMap.MasterBase * 0x10, masterSection)
            || !reader.readArray((UINT32)descriptorMap.MasterBase * 0x10, 3, masters)) {
            return U_INVALID_FLASH_DESCRIPTOR;
        }
        info += UString("\nRegion access settings:");
        info += UString("\nBIOS: ") + masterAccess(masters[0], descriptorVersion);
        info += UString(" ME: ") + masterAccess(masters[1], descriptorVersion);
        info += UString("\nGbE:  ") + masterAccess(masters[2], descriptorVersion);

        // BIOS access table
        if (masters[0] == FLASH_DESCRIPTOR_MAP_ERASED) {
            info += UString("\nBIOS access table: none, the BIOS master is erased");
        }
        else {
            info += UString("\nBIOS access table:")
                + UString("\n      Read  Write")
                + usprintf("\nDesc  %s  %s",
                           masterSection.BiosRead & FLASH_DESCRIPTOR_REGION_ACCESS_DESC ? "Yes " : "No  ",
                           masterSection.BiosWrite & FLASH_DESCRIPTOR_REGION_ACCESS_DESC ? "Yes " : "No  ");
            info += UString("\nBIOS  Yes   Yes")
                + usprintf("\nME    %s  %s",
                           masterSection.BiosRead & FLASH_DESCRIPTOR_REGION_ACCESS_ME ? "Yes " : "No  ",
                           masterSection.BiosWrite & FLASH_DESCRIPTOR_REGION_ACCESS_ME ? "Yes " : "No  ");
            info += usprintf("\nGbE   %s  %s",
                             masterSection.BiosRead & FLASH_DESCRIPTOR_REGION_ACCESS_GBE ? "Yes " : "No  ",
                             masterSection.BiosWrite & FLASH_DESCRIPTOR_REGION_ACCESS_GBE ? "Yes " : "No  ");
            info += usprintf("\nPDR   %s  %s",
                             masterSection.BiosRead & FLASH_DESCRIPTOR_REGION_ACCESS_PDR ? "Yes " : "No  ",
                             masterSection.BiosWrite & FLASH_DESCRIPTOR_REGION_ACCESS_PDR ? "Yes " : "No  ");
        }
    }
    else if (descriptorVersion == 2) {
        // The masters are BIOS, ME, GbE, a reserved one and EC, and the 16 KB layout adds masters 6 and 7
        const UINT32 masterSectionOffset = (UINT32)descriptorMap.MasterBase * 0x10;
        FLASH_DESCRIPTOR_MASTER_SECTION_V2 masterSection;
        std::vector<UINT32> masters;
        if (!reader.read(masterSectionOffset, masterSection)
            || !reader.readArray(masterSectionOffset, resilientLayout ? FLASH_DESCRIPTOR_MASTER_7_INDEX + 1 : 5,
                                 masters)) {
            return U_INVALID_FLASH_DESCRIPTOR;
        }
        info += UString("\nRegion access settings:");
        info += UString("\nBIOS: ") + masterAccess(masters[0], descriptorVersion);
        info += UString("\nME:   ") + masterAccess(masters[1], descriptorVersion);
        info += UString("\nGbE:  ") + masterAccess(masters[2], descriptorVersion);
        info += UString("\nEC:   ") + masterAccess(masters[4], descriptorVersion);

        // Lunar Lake and later put an OSSE master before the ESE one. Only their OSSE region tells them from
        // Meteor Lake and Arrow Lake, so one without that region shows the Meteor Lake masters
        if (resilientLayout) {
            const UINT32 master6 = masters[FLASH_DESCRIPTOR_MASTER_6_INDEX];
            const UINT32 master7 = masters[FLASH_DESCRIPTOR_MASTER_7_INDEX];
            if (osseRegionFound) {
                info += UString("\nOSSE: ") + masterAccess(master6, descriptorVersion);
                info += UString("\nESE:  ") + masterAccess(master7, descriptorVersion);
            }
            else {
                info += UString("\nESE:  ") + masterAccess(master6, descriptorVersion);
            }
        }

        // BIOS access table
        if (masters[0] == FLASH_DESCRIPTOR_MAP_ERASED) {
            info += UString("\nBIOS access table: none, the BIOS master is erased");
        }
        else {
            info += UString("\nBIOS access table:")
                + UString("\n      Read  Write")
                + usprintf("\nDesc  %s  %s",
                           masterSection.BiosRead & FLASH_DESCRIPTOR_REGION_ACCESS_DESC ? "Yes " : "No  ",
                           masterSection.BiosWrite & FLASH_DESCRIPTOR_REGION_ACCESS_DESC ? "Yes " : "No  ");
            info += UString("\nBIOS  Yes   Yes")
                + usprintf("\nME    %s  %s",
                           masterSection.BiosRead & FLASH_DESCRIPTOR_REGION_ACCESS_ME ? "Yes " : "No  ",
                           masterSection.BiosWrite & FLASH_DESCRIPTOR_REGION_ACCESS_ME ? "Yes " : "No  ");
            info += usprintf("\nGbE   %s  %s",
                             masterSection.BiosRead & FLASH_DESCRIPTOR_REGION_ACCESS_GBE ? "Yes " : "No  ",
                             masterSection.BiosWrite & FLASH_DESCRIPTOR_REGION_ACCESS_GBE ? "Yes " : "No  ");
            info += usprintf("\nPDR   %s  %s",
                             masterSection.BiosRead & FLASH_DESCRIPTOR_REGION_ACCESS_PDR ? "Yes " : "No  ",
                             masterSection.BiosWrite & FLASH_DESCRIPTOR_REGION_ACCESS_PDR ? "Yes " : "No  ");
            info += usprintf("\nEC    %s  %s",
                             masterSection.BiosRead & FLASH_DESCRIPTOR_REGION_ACCESS_EC ? "Yes " : "No  ",
                             masterSection.BiosWrite & FLASH_DESCRIPTOR_REGION_ACCESS_EC ? "Yes " : "No  ");
            if (resilientLayout) {
                info += usprintf("\n%-4s  %s  %s", osseRegionFound ? "OSSE" : "ESE",
                                 masterSection.BiosRead & FLASH_DESCRIPTOR_REGION_ACCESS_ESE ? "Yes " : "No  ",
                                 masterSection.BiosWrite & FLASH_DESCRIPTOR_REGION_ACCESS_ESE ? "Yes " : "No  ");
            }
        }

        // Prepend descriptor version if present. Some Coffee Lake and later descriptors leave the field zero,
        // which is no version either
        if (descriptorMap.DescriptorVersion != FLASH_DESCRIPTOR_VERSION_INVALID
            && descriptorMap.DescriptorVersion != 0) {
            const FLASH_DESCRIPTOR_VERSION* version =
                reinterpret_cast<const FLASH_DESCRIPTOR_VERSION*>(&descriptorMap.DescriptorVersion);
            UString versionStr = usprintf("Flash descriptor version: %d.%d", version->Major, version->Minor);
            if (version->Major != FLASH_DESCRIPTOR_VERSION_MAJOR
                || version->Minor != FLASH_DESCRIPTOR_VERSION_MINOR) {
                versionStr += ", unknown";
                msgWarning(IntelImageMessages::VersionUnknown,
                           usprintf("Unknown flash descriptor version %d.%d", version->Major, version->Minor));
            }
            info = versionStr + "\n" + info;
        }
    }

    // VSCC table
    // The table is part of the descriptor: one that runs past it would list bytes of the next region. Descriptors
    // without a table, such as some server ones, leave the upper map erased
    UINT32 upperMapDword = 0;
    if (!reader.read(FLASH_DESCRIPTOR_UPPER_MAP_BASE, upperMapDword)) {
        return U_INVALID_FLASH_DESCRIPTOR;
    }
    const UINT32 vsccTableOffset = (UINT32)upperMap.VsccTableBase << 4;
    const UINT32 vsccTableBytes = (UINT32)upperMap.VsccTableSize * sizeof(UINT32);
    UINT32 vsccEntries = 0;
    if (upperMapDword != FLASH_DESCRIPTOR_MAP_ERASED) {
        if (vsccTableOffset + vsccTableBytes <= FLASH_DESCRIPTOR_SIZE) {
            vsccEntries = vsccTableBytes / sizeof(VSCC_TABLE_ENTRY);
        }
        else {
            msgError(IntelImageMessages::VsccTableTooBig,
                     usprintf("VSCC table at %Xh, %Xh bytes, runs past the descriptor", vsccTableOffset,
                              vsccTableBytes),
                     index);
        }
    }
    info += UString("\nFlash chips in VSCC table:");
    VSCC_TABLE_ENTRY entry;
    UINT8 chipsListed = 0;
    for (UINT32 i = 0; i < vsccEntries; i++) {
        if (!reader.read(vsccTableOffset + i * sizeof(VSCC_TABLE_ENTRY), entry))
            break;
        // ICH9 tables leave their unused slots zero
        if (entry.VendorId == 0 && entry.DeviceId0 == 0 && entry.DeviceId1 == 0)
            continue;
        chipsListed++;
        UString jedecId = jedecIdToUString(entry.VendorId, entry.DeviceId0, entry.DeviceId1);
        info += usprintf("\n%02X%02X%02X (", entry.VendorId, entry.DeviceId0, entry.DeviceId1)
            + jedecId
            + UString(")");
        if (jedecId.startsWith("Unknown")) {
            msgWarning(IntelImageMessages::FlashChipUnknown,
                       usprintf("SPI flash with unknown JEDEC ID %02X%02X%02X found in VSCC table", entry.VendorId,
                                entry.DeviceId0, entry.DeviceId1),
                       index);
        }
    }
    // Meteor Lake and later descriptors, and a few older ones, give the VSCC table no entries. Saying so keeps
    // the heading from reading as a list that failed to show
    if (chipsListed == 0)
        info += UString(" none");

    // Add descriptor tree item
    UModelIndex regionIndex = model->addItem(0, Types::Region, Subtypes::DescriptorRegion, name, UString(), info,
                                             UByteArray(), body, UByteArray(), Fixed, index);

    // The 16 KB layout splits the region into the descriptor, its backup copy, a second backup slot and spare
    // space, 4 KB each
    if (resilientLayout) {
        const UINT8 partSubtypes[] = { Subtypes::MainFlashDescriptor, Subtypes::BackupFlashDescriptor,
                                       Subtypes::BackupFlashDescriptor, Subtypes::SpareFlashDescriptor };
        const char* partNames[] = { "Descriptor", "Backup 1", "Backup 2", "Spare" };
        for (UINT32 i = 0; i < sizeof(partSubtypes); i++) {
            const UINT32 partOffset = i * FLASH_DESCRIPTOR_SIZE;
            model->addItem(partOffset, Types::FlashDescriptor, partSubtypes[i], UString(partNames[i]), UString(),
                           UString(), UByteArray(), body.mid(partOffset, FLASH_DESCRIPTOR_SIZE), UByteArray(),
                           Fixed, regionIndex);
        }
    }

    // Parse regions
    USTATUS result = U_SUCCESS;
    USTATUS parseResult = U_SUCCESS;
    for (size_t i = 0; i < regions.size(); i++) {
        region = regions[i];
        switch (region.type) {
            case Subtypes::BiosRegion:
                result = parseBiosRegion(region.data, region.offset, index, regionIndex);
                break;
            case Subtypes::MeRegion: result = parseMeRegion(region.data, region.offset, index, regionIndex); break;
            case Subtypes::OsseRegion:
                result = parseOsseRegion(region.data, region.offset, index, regionIndex);
                break;
            case Subtypes::ImdRegion:
                result = parseImdRegion(region.data, region.offset, index, regionIndex);
                break;
            case Subtypes::GbeRegion:
                result = parseGbeRegion(region.data, region.offset, index, regionIndex);
                break;
            case Subtypes::PdrRegion:
                result = parsePdrRegion(region.data, region.offset, index, regionIndex);
                break;
            case Subtypes::DevExp1Region:
                result = parseDevExp1Region(region.data, region.offset, index, regionIndex);
                break;
            case Subtypes::Bios2Region:
            case Subtypes::MicrocodeRegion:
            case Subtypes::EcRegion:
            case Subtypes::DevExp2Region:
            case Subtypes::IeRegion:
            case Subtypes::Tgbe1Region:
            case Subtypes::Tgbe2Region:
            case Subtypes::Reserved1Region:
            case Subtypes::Reserved2Region:
            case Subtypes::PttRegion:
            case Subtypes::PaddingRegion:
            case Subtypes::EseRegion:
                result = parseGenericRegion(region.type, region.data, region.offset, index, regionIndex);
                // Vendors keep copies of volumes and other firmware in them, and finding none is no error
                if (!result)
                    (void)parseRawArea(regionIndex);
                break;
            case Subtypes::ZeroPadding:
            case Subtypes::OnePadding:
                regionIndex =
                    addPadding(model, region.offset, intelImage.mid(region.offset, region.length), index);
                result = U_SUCCESS;
                break;
            case Subtypes::DataPadding:
                // Data outside of every region can hold volumes and firmware too, as a gap of an AMD image can
                parseGap(index, region.offset, region.length, UModelIndex(), true);
                result = U_SUCCESS;
                break;
            default:
                msgWarning(IntelImageMessages::RegionTypeUnknown, UString("Region of unknown type found"), index);
                result = U_INVALID_FLASH_DESCRIPTOR;
        }
        if (region.missing != 0)
            model->addInfoLine(regionIndex,
                               usprintf("Missing at the end: %Xh (%u)", region.missing, region.missing));
        // Store the first failed result as a final result
        if (!parseResult && result) {
            parseResult = result;
        }
    }

    return parseResult;
}

USTATUS FfsParser::parseGbeRegion(const UByteArray & gbe, const UINT32 localOffset, const UModelIndex & parent,
                                  UModelIndex & index)
{
    // Check sanity
    if (gbe.isEmpty())
        return U_EMPTY_REGION;
    const ByteReader reader(gbe);
    GBE_MAC_ADDRESS mac;
    GBE_VERSION version;
    if (!reader.read(0, mac) || !reader.read(GBE_VERSION_OFFSET, version))
        return U_INVALID_REGION;

    // Get info
    UString name("GbE region");
    UString info =
        usprintf("MAC: %02X:%02X:%02X:%02X:%02X:%02X\nVersion: %u.%u", mac.vendor[0], mac.vendor[1], mac.vendor[2],
                 mac.device[0], mac.device[1], mac.device[2], version.major, version.minor);

    // Add tree item
    index = model->addItem(localOffset, Types::Region, Subtypes::GbeRegion, name, UString(), info, UByteArray(),
                           gbe, UByteArray(), Fixed, parent);

    return U_SUCCESS;
}

USTATUS FfsParser::parseMeRegion(const UByteArray & me, const UINT32 localOffset, const UModelIndex & parent,
                                 UModelIndex & index)
{
    // Check sanity
    if (me.isEmpty())
        return U_EMPTY_REGION;

    // Get info
    UString name("ME region");
    UString info;

    // Parse region
    bool emptyRegion = false;
    // Check for empty region
    auto c = uniformByte(me);
    if (c <= UINT8_MAX) {
        // Further parsing not needed
        emptyRegion = true;
        info = usprintf("State: empty (%02Xh)", (UINT8)c);
    }

    // Add tree item
    index = model->addItem(localOffset, Types::Region, Subtypes::MeRegion, name, UString(), info, UByteArray(), me,
                           UByteArray(), Fixed, parent);

    // Show messages
    if (emptyRegion) {
        msgWarning(MeMessages::RegionEmpty, UString("ME region is empty"), index);
    }
    else {
        meParser->parseMeRegionBody(index);
    }

    return U_SUCCESS;
}

USTATUS FfsParser::parseOsseRegion(const UByteArray & osse, const UINT32 localOffset, const UModelIndex & parent,
                                   UModelIndex & index)
{
    // The region was told from an Innovation Engine one by its layout, so it is never empty, and the ME parser
    // reads its partitions
    index = model->addItem(localOffset, Types::Region, Subtypes::OsseRegion, UString("OSSE region"), UString(),
                           UString(), UByteArray(), osse, UByteArray(), Fixed, parent);
    meParser->parseOsseRegionBody(index);
    return U_SUCCESS;
}

// The name of an $IMD property the way other fields are written, as images keep it in lower case: the words
// between underscores start with a capital letter, and "cpu" and "id" are all capitals
static UString imdPropertyName(std::string name)
{
    size_t start = 0;
    while (start < name.size()) {
        const size_t end = std::min(name.find('_', start), name.size());
        const std::string word = name.substr(start, end - start);
        const size_t capitals = (word == "cpu" || word == "id") ? word.size() : 1;
        for (size_t i = start; i < std::min(start + capitals, end); i++) {
            if (name[i] >= 'a' && name[i] <= 'z')
                name[i] = (char)(name[i] - 'a' + 'A');
        }
        start = end + 1;
    }
    return paddedString(name.data(), (UINT32)name.size());
}

// The properties that fill an $IMD record from offset to end: a key and a value, each a length byte and that many
// bytes, as a line each. Nothing tells the values' types, so they are shown as bytes
static bool imdProperties(const UByteArray & imd, UINT32 offset, const UINT32 end, UString & text)
{
    const ByteReader reader(imd);
    while (offset < end) {
        UINT8 keyLength = 0;
        UINT8 valueLength = 0;
        if (!reader.read(offset, keyLength)
            || (UINT64)offset + 1 + keyLength >= end
            || !reader.read(offset + 1 + keyLength, valueLength)
            || (UINT64)offset + 2 + keyLength + valueLength > end)
            return false;
        text +=
            UString("\n") + imdPropertyName(std::string(imd.constData() + offset + 1, keyLength)) + UString(":");
        for (UINT32 i = 0; i < valueLength; i++)
            text += usprintf(" %02X", (UINT8)imd.at(offset + 2 + keyLength + i));
        offset += 2 + keyLength + valueLength;
    }
    return true;
}

// The $IMD directory is a table in the region with the records as its entries, though no record names an offset
// or a size in the image. A record that doesn't fit ends the table, and the rest of the directory is padding
USTATUS FfsParser::parseImdRegion(const UByteArray & imd, const UINT32 localOffset, const UModelIndex & parent,
                                  UModelIndex & index)
{
    // The region was told by its header and CRC-32, so the header is there and the directory lies in the region
    const ByteReader reader(imd);
    IMD_HEADER header;
    if (!reader.read(0, header))
        return U_INVALID_REGION;

    // The records are found first, so the directory's info can count them
    std::vector<UINT32> offsets;
    UINT32 offset = sizeof(IMD_HEADER);
    while (offset < header.Size) {
        IMD_RECORD record;
        if (header.Size - offset < sizeof(IMD_RECORD)
            || !reader.read(offset, record)
            || record.Length < sizeof(IMD_RECORD)
            || record.Length > header.Size - offset)
            break;
        offsets.push_back(offset);
        offset += record.Length;
    }

    index = model->addItem(localOffset, Types::Region, Subtypes::ImdRegion, UString("IMD region"), UString(),
                           UString(), UByteArray(), imd, UByteArray(), Fixed, parent);
    const UByteArray directory = imd.left(header.Size);
    const UString info = usprintf("Unknown: %Xh\nCRC32: %08Xh, valid\nRecords: %u", header.Unknown, header.Crc32,
                                  (UINT32)offsets.size());
    const UModelIndex directoryIndex = model->addItem(
        0, Types::DirectoryTable, Subtypes::ImdDirectory, UString("$IMD directory"), UString(), info,
        directory.left(sizeof(IMD_HEADER)), directory.mid(sizeof(IMD_HEADER)), UByteArray(), Fixed, index);
    for (size_t i = 0; i < offsets.size(); i++) {
        IMD_RECORD record;
        (void)reader.read(offsets[i], record);
        UString name = paddedString(record.Name, sizeof(record.Name));
        if (name.isEmpty())
            name = UString("$IMD record");
        UString recordInfo =
            usprintf("Type: %u\nVersion: %u.%u.%u.%u\nValue: %Xh\nUnknown: %Xh", record.Type, record.Version[0],
                     record.Version[1], record.Version[2], record.Version[3], record.Value, record.Unknown);
        const bool propertiesFit =
            imdProperties(imd, offsets[i] + sizeof(IMD_RECORD), offsets[i] + record.Length, recordInfo);
        const UModelIndex recordIndex =
            model->addItem(offsets[i], Types::DirectoryTableEntry, Subtypes::ImdDirectory, name, UString(),
                           recordInfo, directory.mid(offsets[i], sizeof(IMD_RECORD)),
                           directory.mid(offsets[i] + sizeof(IMD_RECORD), record.Length - sizeof(IMD_RECORD)),
                           UByteArray(), Fixed, directoryIndex);
        if (!propertiesFit)
            msgError(ImdMessages::PropertiesTooBig,
                     usprintf("Properties of $IMD record at %Xh run past it", offsets[i]), recordIndex);
    }
    if (offset < header.Size) {
        msgError(ImdMessages::RecordTooBig, usprintf("$IMD record at %Xh doesn't fit in the directory", offset),
                 directoryIndex);
        addPadding(model, offset, directory.mid(offset), directoryIndex);
    }
    if (header.Size < (UINT32)imd.size())
        addPadding(model, header.Size, imd.mid(header.Size), index);
    return U_SUCCESS;
}

USTATUS FfsParser::parsePdrRegion(const UByteArray & pdr, const UINT32 localOffset, const UModelIndex & parent,
                                  UModelIndex & index)
{
    // Check sanity
    if (pdr.isEmpty())
        return U_EMPTY_REGION;

    // Get info
    UString name("PDR region");
    UString info;

    // Check for empty region
    bool emptyRegion = false;
    auto c = uniformByte(pdr);
    if (c <= UINT8_MAX) {
        // Further parsing not needed
        emptyRegion = true;
        info = usprintf("State: empty (%02Xh)", (UINT8)c);
    }

    // Add tree item
    index = model->addItem(localOffset, Types::Region, Subtypes::PdrRegion, name, UString(), info, UByteArray(),
                           pdr, UByteArray(), Fixed, parent);

    if (!emptyRegion) {
        // Parse PDR region as raw area
        USTATUS result = parseRawArea(index);
        if (result && result != U_VOLUMES_NOT_FOUND && result != U_INVALID_VOLUME && result != U_STORES_NOT_FOUND)
            return result;
    }

    return U_SUCCESS;
}

USTATUS FfsParser::parseDevExp1Region(const UByteArray & devExp1, const UINT32 localOffset,
                                      const UModelIndex & parent, UModelIndex & index)
{
    // Check sanity
    if (devExp1.isEmpty())
        return U_EMPTY_REGION;

    // Get info
    UString name("DevExp1 region");
    UString info;

    // Check for empty region
    bool emptyRegion = false;
    auto c = uniformByte(devExp1);
    if (c <= UINT8_MAX) {
        // Further parsing not needed
        emptyRegion = true;
        info = usprintf("State: empty (%02Xh)", (UINT8)c);
    }

    // Add tree item
    index = model->addItem(localOffset, Types::Region, Subtypes::DevExp1Region, name, UString(), info,
                           UByteArray(), devExp1, UByteArray(), Fixed, parent);

    // Client platforms keep ME data partitions here behind an FPT, but server platforms other data, such as
    // option ROMs, so only a region that starts with an FPT is parsed as ME data
    const ByteReader reader(devExp1);
    UINT32 signature = 0;
    UINT32 bypassedSignature = 0;
    const bool startsWithFpt = (reader.read(0, signature) && signature == FPT_HEADER_SIGNATURE)
        || (reader.read(ME_ROM_BYPASS_VECTOR_SIZE, bypassedSignature)
            && bypassedSignature == FPT_HEADER_SIGNATURE);
    if (!emptyRegion && startsWithFpt) {
        meParser->parseMeRegionBody(index);
    }
    return U_SUCCESS;
}

USTATUS FfsParser::parseGenericRegion(const UINT8 subtype, const UByteArray & region, const UINT32 localOffset,
                                      const UModelIndex & parent, UModelIndex & index)
{
    // Check sanity
    if (region.isEmpty())
        return U_EMPTY_REGION;

    // Get info
    UString name = itemSubtypeToUString(Types::Region, subtype) + UString(" region");
    UString info;

    // Check for empty region
    auto c = uniformByte(region);
    if (c <= UINT8_MAX) {
        // Further parsing not needed
        info = usprintf("State: empty (%02Xh)", (UINT8)c);
    }

    // Add tree item
    index = model->addItem(localOffset, Types::Region, subtype, name, UString(), info, UByteArray(), region,
                           UByteArray(), Fixed, parent);

    return U_SUCCESS;
}

USTATUS FfsParser::parseBiosRegion(const UByteArray & bios, const UINT32 localOffset, const UModelIndex & parent,
                                   UModelIndex & index)
{
    // Sanity check
    if (bios.isEmpty())
        return U_EMPTY_REGION;

    // Get info
    UString name("BIOS region");

    // Add tree item
    index = model->addItem(localOffset, Types::Region, Subtypes::BiosRegion, name, UString(), UString(),
                           UByteArray(), bios, UByteArray(), Fixed, parent);

    return parseRawArea(index);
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

USTATUS FfsParser::parseRawArea(const UModelIndex & index, const UINT32 areaOffset, const UINT32 areaSize)
{
    // Sanity check
    if (!index.isValid())
        return U_INVALID_PARAMETER;
    if (nestedTooDeep(index))
        return U_SUCCESS;
    if (areaOffset == 0 && areaSize == UINT32_MAX && parsePhoenixFlash(index))
        return U_SUCCESS;

    // Get item data, items of a part of the body are at their offset from the start of the item as well
    UByteArray data = model->wholeBody(index).mid(areaOffset, areaSize > (UINT32)INT32_MAX ? -1 : (int)areaSize);
    UINT32 headerSize = model->headerSize(index) + areaOffset;

    // Search for the first item
    UINT8 prevItemType = 0;
    UINT32 prevItemOffset = 0;
    UINT32 prevItemSize = 0;
    UINT32 prevItemAltSize = 0;

    UINT32 coveredEnd = 0;
    USTATUS result = findNextRawAreaItem(index, data, 0, prevItemType, prevItemOffset, prevItemSize,
                                         prevItemAltSize, false, &coveredEnd);
    if (result) {
        // No need to parse further
        return U_STORES_NOT_FOUND;
    }

    // Set base of protected regions to be the first volume
    if (model->type(index) == Types::Region && model->subtype(index) == Subtypes::BiosRegion) {
        imageState.protectedRegionsBase = (UINT64)model->base(index) + areaOffset + prevItemOffset;
    }

    // Paddings fix the items above them in place, which an area of nothing but NSDB stores, FITs and components a
    // FIT can list doesn't need. Those the FIT does list are fixed once it is parsed
    const std::vector<AncestorState> ancestorStates = saveAncestorStates(index);

    // First item is not at the beginning of this raw area
    if (prevItemOffset > 0) {
        UByteArray padding = data.left(prevItemOffset);
        // Add tree item
        addRawAreaPadding(headerSize, padding, index);
    }

    // Search for and parse all items
    UINT8 itemType = prevItemType;
    UINT32 itemOffset = prevItemOffset;
    UINT32 itemSize = prevItemSize;
    UINT32 itemAltSize = prevItemAltSize;
    std::vector<SPLIT_PARTITION_INFO> splitPartitions;
    bool onlyMovableItems = true;

    while (!result) {
        UINT32 itemSignature = 0;
        (void)ByteReader(data).read(itemOffset, itemSignature);
        const bool nsdbStore = itemType == Types::DirectoryTable && itemSignature == NSDB_STORE_SIGNATURE;
        const bool fit = itemType == Types::DirectoryTable && itemSignature == (UINT32)INTEL_FIT_SIGNATURE;
        const bool hpRangeTable = itemType == Types::DirectoryTable && itemSignature == 0;
        onlyMovableItems = onlyMovableItems
            && (nsdbStore || fit || itemType == Types::IntelAcm || itemType == Types::BootGuardManifest);

        // Padding between items, the size of the first item isn't checked yet and its end can wrap 32 bits
        if ((UINT64)itemOffset > (UINT64)prevItemOffset + prevItemSize) {
            UINT32 paddingOffset = prevItemOffset + prevItemSize;
            UINT32 paddingSize = itemOffset - paddingOffset;
            UByteArray padding = data.mid(paddingOffset, paddingSize);

            // Add tree item
            addRawAreaPadding(headerSize + paddingOffset, padding, index);
        }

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

            // Update variables
            prevItemOffset = itemOffset;
            prevItemSize = (UINT32)padding.size();
            break;
        }

        // Parse current volume header
        if (itemType == Types::Volume) {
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
        else if (itemType == Types::IntelMicrocode) {
            UModelIndex microcodeIndex;
            UByteArray microcode = data.mid(itemOffset, itemSize);
            result = parseIntelMicrocodeHeader(microcode, headerSize + itemOffset, index, microcodeIndex);
            if (result) {
                msgError(RawAreaMessages::IntelMicrocodeFailed,
                         UString("Intel microcode header parsing failed with error ") + errorCodeToUString(result),
                         index);
                // Parsing failed, need to add the candidate as Padding
                if (!microcodeIndex.isValid()) {
                    addPadding(model, headerSize + itemOffset, microcode, index);
                }
            }
        }
        else if (itemType == Types::AmdMicrocode) {
            UModelIndex microcodeIndex;
            UByteArray microcode = data.mid(itemOffset, itemSize);
            result = parseAmdMicrocodeHeader(microcode, headerSize + itemOffset, index, microcodeIndex);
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
            result = parseBpdtRegion(bpdtStore, 0, 0, bpdtIndex, bpdtPtIndex, meVersion, &splitPartitions);
            if (result) {
                msgError(RawAreaMessages::BpdtStoreFailed,
                         UString("BPDT store parsing failed with error ") + errorCodeToUString(result), index);
            }
        }
        else if (itemType == Types::IntelAcm || itemType == Types::BootGuardManifest) {
            const UByteArray component = data.mid(itemOffset, itemSize);
            result = itemType == Types::IntelAcm
                ? parseIntelAcm(component, headerSize + itemOffset, index)
                : parseBootGuardManifest(component, headerSize + itemOffset, index);
            if (result)
                addPadding(model, headerSize + itemOffset, component, index);
        }
        else if (itemType == Types::ControllerFirmware) {
            const UByteArray firmware = data.mid(itemOffset, itemSize);
            result = parseControllerFirmware(firmware, headerSize + itemOffset, index);
            if (result)
                addPadding(model, headerSize + itemOffset, firmware, index);
        }
        else if (itemType == Types::OptionRom || itemType == Types::VideoBiosTable || itemType == Types::Picture) {
            const UByteArray block = data.mid(itemOffset, itemSize);
            UINT32 coveredSize = 0;
            EMBEDDED_DATA_INFO item;
            (void)embeddedDataSize(block, 0, coveredSize, item);
            model->addItem(headerSize + itemOffset, itemType, item.subtype, item.name, item.text, item.info,
                           block.left(item.headerSize), block.mid(item.headerSize), UByteArray(),
                           fixedStateInRawArea(model, index), index);
        }
        else if (itemType == Types::VendorData) {
            const UByteArray block = data.mid(itemOffset, itemSize);
            result = parseVendorData(block, headerSize + itemOffset, index);
            if (result)
                addPadding(model, headerSize + itemOffset, block, index);
        }
        else if (const RawAreaFormat* format = rawAreaFormatByType(itemType)) {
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
                if ((UINT32)rest.size() == restSize && isUniformByte(rest, 0xFF)) {
                    model->setAlignmentBytes(model->index(model->rowCount(index) - 1, 0, index), rest);
                    itemSize += restSize;
                }
            }
        }
        else if (itemType == Types::StartupApDataEntry) {
            // The other processors start at its address in the flash, whatever item it lies in
            const UModelIndex startupIndex = model->addItem(
                headerSize + itemOffset, Types::StartupApDataEntry, Subtypes::x86128kStartupApDataEntry,
                UString("Startup AP data"), UString(), UString("Jump target: F000:FFD0"), UByteArray(),
                data.mid(itemOffset, itemSize), UByteArray(), Fixed, index);
            addPin(startupIndex, PinReasons::LocatedByAddress);
        }
        else if (itemType == Types::DirectoryTable) {
            UByteArray store = data.mid(itemOffset, itemSize);
            result = fit       ? parseFitTable(store, headerSize + itemOffset, index)
                : nsdbStore    ? parseNsdbStore(store, headerSize + itemOffset, index)
                : hpRangeTable ? parseHpRangeTable(store, headerSize + itemOffset, index)
                               : parseLenvStore(store, headerSize + itemOffset, index);
            if (result) {
                msgError(RawAreaMessages::StoreFailed,
                         usprintf("%s parsing failed with error ",
                                  fit ? "FIT"
                                      : nsdbStore    ? "NSDB store"
                                      : hpRangeTable ? "HP signed range table"
                                                     : "LENV store")
                             + errorCodeToUString(result),
                         index);
                addPadding(model, headerSize + itemOffset, store, index);
            }
        }
        else if (itemType == Types::InsydeFlashDeviceMapStore) {
            try {
                UByteArray fdm = data.mid(itemOffset, itemSize);
                umemstream is(fdm.constData(), fdm.size());
                kaitai::kstream ks(&is);
                insyde_fdm_t parsed(&ks);
                // Entries are parsed lazily, parse them before adding any items, so a failure only adds padding
                (void)parsed.entries();
                UINT32 storeSize = (UINT32)fdm.size();

                // Construct header and body
                UByteArray header = fdm.left(parsed.data_offset());
                UByteArray body = fdm.mid(header.size(), storeSize - header.size());

                // Add info
                UString name = UString("Insyde H2O FlashDeviceMap");
                UString info = usprintf(
                    "Entry size: %Xh (%u)\nEntry format: %02Xh\nRevision: %02Xh\nExtension count: %u\nFlash descriptor base address: %08Xh\nChecksum: %02Xh",
                    parsed.entry_size(), parsed.entry_size(), parsed.entry_format(), parsed.revision(),
                    parsed.num_extensions(), (UINT32)parsed.fd_base_address(), parsed.checksum());
                // Check header checksum
                {
                    UByteArray tempHeader = data.mid(itemOffset, sizeof(INSYDE_FLASH_DEVICE_MAP_HEADER));
                    INSYDE_FLASH_DEVICE_MAP_HEADER* tempFdmHeader =
                        reinterpret_cast<INSYDE_FLASH_DEVICE_MAP_HEADER*>(tempHeader.data());
                    tempFdmHeader->Checksum = 0;
                    UINT8 calculated = calculateChecksum8(reinterpret_cast<const UINT8*>(tempFdmHeader),
                                                          (UINT32)tempHeader.size());
                    if (calculated == parsed.checksum()) {
                        info += UString(", valid");
                    }
                    else {
                        info += usprintf(", invalid, should be %02Xh", calculated);
                    }
                }

                // Add header tree item
                UModelIndex headerIndex =
                    model->addItem(headerSize + itemOffset, Types::InsydeFlashDeviceMapStore, 0, name, UString(),
                                   info, header, body, UByteArray(), Fixed, index);

                // Check if we can add entries
                if (parsed._is_null_entries()) {
                    msgWarning(FdmMessages::EntryFormatUnknown,
                               UString("FlashDeviceMap store with unknown entry format or size"), headerIndex);
                }
                else {
                    // Add entries
                    UINT32 entryOffset = parsed.data_offset();
                    bool protectedRangeFound = false;
                    for (const auto & entry : *parsed.entries()->entries()) {
                        const EFI_GUID guid = *reinterpret_cast<const EFI_GUID*>(entry->guid().c_str());
                        name = insydeFlashDeviceMapEntryTypeGuidToUString(guid);
                        UString text;
                        header = data.mid(itemOffset + entryOffset, sizeof(INSYDE_FLASH_DEVICE_MAP_ENTRY));
                        body = data.mid(itemOffset + entryOffset + header.size(),
                                        parsed.entry_size() - header.size());

                        // Add info
                        UINT32 entrySize = (UINT32)header.size() + (UINT32)body.size();
                        info = UString("Region type: ") + guidToUString(guid, false) + "\n";
                        const std::string regionId = entry->region_id();
                        info += UString("Region ID: ");
                        for (size_t i = 0; i < regionId.size(); i++) {
                            info += usprintf("%02X", (UINT8)regionId[i]);
                        }
                        info += usprintf("\nRegion address: %08Xh\nRegion size: %08Xh\nAttributes: %08Xh (",
                                         (UINT32)entry->region_base(), (UINT32)entry->region_size(),
                                         entry->attributes());

                        // Add attributes
                        // Ignored or Valid
                        if ((entry->attributes() & INSYDE_FLASH_DEVICE_MAP_ENTRY_ATTRIBUTE_IGNORED) == 0) {
                            info += UString("EntryValid");
                        }
                        else if ((entry->attributes() & INSYDE_FLASH_DEVICE_MAP_ENTRY_ATTRIBUTE_IGNORED)
                                 == INSYDE_FLASH_DEVICE_MAP_ENTRY_ATTRIBUTE_IGNORED) {
                            info += UString("EntryIgnored");
                        }
                        // HashIgnored or HashVerified
                        if ((entry->attributes() & INSYDE_FLASH_DEVICE_MAP_ENTRY_ATTRIBUTE_MODIFIABLE) == 0) {
                            info += UString(", HashVerified");
                        }
                        else if ((entry->attributes() & INSYDE_FLASH_DEVICE_MAP_ENTRY_ATTRIBUTE_MODIFIABLE)
                                 == INSYDE_FLASH_DEVICE_MAP_ENTRY_ATTRIBUTE_MODIFIABLE) {
                            info += UString(", HashIgnored");
                        }
                        // Unknown attributes other than the two known above
                        if (entry->attributes() > INSYDE_FLASH_DEVICE_MAP_ENTRY_ATTRIBUTE_IGNORED
                                + INSYDE_FLASH_DEVICE_MAP_ENTRY_ATTRIBUTE_MODIFIABLE) {
                            UINT32 unknown_attributes = entry->attributes()
                                & ~(UINT32)(INSYDE_FLASH_DEVICE_MAP_ENTRY_ATTRIBUTE_IGNORED
                                            | INSYDE_FLASH_DEVICE_MAP_ENTRY_ATTRIBUTE_MODIFIABLE);
                            info += usprintf(", Unknown %08Xh", unknown_attributes);
                            msgWarning(
                                FdmMessages::EntryAttributesUnknown,
                                usprintf("FlashDeviceMap entry with unknown attributes %08Xh", unknown_attributes),
                                headerIndex);
                        }
                        info += UString(")");

                        // Add hash
                        info += UString("\nSHA256: ");
                        for (UINT16 j = 0; j < (UINT16)body.size(); j++) {
                            info += usprintf("%02X", (UINT8)body.constData()[j]);
                        }

                        PROTECTED_RANGE range = { };
                        const bool hashVerified =
                            (entry->attributes() & INSYDE_FLASH_DEVICE_MAP_ENTRY_ATTRIBUTE_MODIFIABLE) == 0;
                        if (hashVerified) {
                            if (!protectedRangeFound) {
                                securityInfo +=
                                    usprintf("Insyde Flash Device Map found at base %08Xh\nProtected ranges:\n",
                                             model->base(headerIndex));
                                protectedRangeFound = true;
                            }

                            // Add this region to the list of Insyde protected regions
                            range.Offset = (UINT32)entry->region_base();
                            range.Size = (UINT32)entry->region_size();
                            range.AlgorithmId = TCG_HASH_ALGORITHM_ID_SHA256;
                            range.Type = PROTECTED_RANGE_VENDOR_HASH_INSYDE;
                            range.Hash = body;

                            securityInfo += usprintf("Address: %08Xh Size: %Xh\nHash: ", range.Offset, range.Size)
                                + UString(body.toHex().constData())
                                + "\n";
                        }

                        // Add tree item
                        range.Source = model->addItem(entryOffset, Types::InsydeFlashDeviceMapEntry, 0, name, text,
                                                      info, header, body, UByteArray(), Fixed, headerIndex);
                        if (hashVerified)
                            protectedRanges.push_back(range);

                        entryOffset += entrySize;
                    }

                    if (protectedRangeFound) {
                        securityInfo += "\n";
                    }
                }
            }
            catch (...) {
                // Parsing failed, need to add the candidate as Padding
                UByteArray padding = data.mid(itemOffset, itemSize);

                // Add tree item
                addPadding(model, headerSize + itemOffset, padding, index);
            }
        }
        else if (itemType == Types::DellDvarStore) {
            try {
                UByteArray dvar = data.mid(itemOffset, itemSize);
                umemstream is(dvar.constData(), dvar.size());
                kaitai::kstream ks(&is);
                dell_dvar_t parsed(&ks);
                UINT32 storeSize = (UINT32)dvar.size();

                // Construct header and body
                UByteArray header = dvar.left(parsed.data_offset());
                UByteArray body = dvar.mid(header.size(), storeSize - header.size());

                // Add info
                UString name = UString("Dell DVAR Store");
                UString info = usprintf("Flags: %02Xh", parsed.flags());

                // Add header tree item
                UModelIndex headerIndex =
                    model->addItem(headerSize + itemOffset, Types::DellDvarStore, 0, name, UString(), info, header,
                                   body, UByteArray(), Fixed, index);

                // Add entries
                std::map<UINT16, EFI_GUID> guidMap;
                UINT32 entryOffset = parsed.data_offset();
                for (const auto & entry : *parsed.entries()) {
                    // This is the terminating entry, needs special processing
                    if (entry->_is_null_flags_c()) {
                        // Add free space or padding after all entries, if needed
                        if (entryOffset < storeSize) {
                            UByteArray freeSpace = dvar.mid(entryOffset, storeSize - entryOffset);
                            // Check that remaining unparsed bytes are actually empty
                            if (isUniformByte(freeSpace, NVRAM_ERASED_BYTE)) { // Free space
                                // Add tree item
                                model->addItem(entryOffset, Types::FreeSpace, 0, UString("Free space"), UString(),
                                               UString(), UByteArray(), freeSpace, UByteArray(), Fixed,
                                               headerIndex);
                            }
                            else {
                                // Add tree item
                                addPadding(model, entryOffset, freeSpace, headerIndex);
                            }
                        }
                        break;
                    }

                    // Check entry format to be known
                    bool formatKnown = true;
                    // Check state to be known
                    if (entry->state() != DVAR_ENTRY_STATE_STORING
                        && entry->state() != DVAR_ENTRY_STATE_STORED
                        && entry->state() != DVAR_ENTRY_STATE_DELETING
                        && entry->state() != DVAR_ENTRY_STATE_DELETED) {
                        formatKnown = false;
                        msgWarning(DvarMessages::EntryStateUnknown,
                                   usprintf("DVAR entry with unknown state %02X", entry->state()), headerIndex);
                    }

                    // Check flags to be known
                    const bool hasGuid = (entry->flags() & DVAR_ENTRY_FLAG_NAMESPACE_GUID) != 0;
                    const UINT8 nameFlags = entry->flags() & ~DVAR_ENTRY_FLAG_NAMESPACE_GUID;
                    const bool hasNameString = nameFlags == DVAR_ENTRY_FLAG_NAME_STRING;
                    if (nameFlags != DVAR_ENTRY_FLAG_NAME_ID && !hasNameString) {
                        formatKnown = false;
                        msgWarning(DvarMessages::EntryFlagsUnknown,
                                   usprintf("DVAR entry with unknown flags %02X", entry->flags()), headerIndex);
                    }

                    // Check type to be known
                    const bool hasNameId16 = entry->type() == DVAR_ENTRY_TYPE_NAME_ID_16_DATA_SIZE_8
                        || entry->type() == DVAR_ENTRY_TYPE_NAME_ID_16_DATA_SIZE_16;
                    const bool hasDataSize16 = entry->type() == DVAR_ENTRY_TYPE_DATA_SIZE_16
                        || entry->type() == DVAR_ENTRY_TYPE_NAME_ID_16_DATA_SIZE_16;
                    if (entry->type() != DVAR_ENTRY_TYPE_NAME_ID_8_DATA_SIZE_8
                        && (hasNameString ? entry->type() != DVAR_ENTRY_TYPE_DATA_SIZE_16 : !hasNameId16)) {
                        formatKnown = false;
                        msgWarning(DvarMessages::EntryTypeUnknown,
                                   usprintf("DVAR entry with unknown type %02X", entry->type()), headerIndex);
                    }

                    // This is an unknown entry
                    if (!formatKnown) {
                        // No way to continue from here, because we can not be sure that the rest of the store got parsed correctly
                        UByteArray padding = dvar.mid(entryOffset, storeSize - entryOffset);

                        // Add tree item
                        addPadding(model, entryOffset, padding, headerIndex);
                        break;
                    }
                    // This is a normal entry
                    else {
                        // The fields before the data: the header, the GUID, the name and the data size
                        const std::string nameString = hasNameString ? entry->name() : std::string();
                        const UINT32 nameId =
                            hasNameString ? 0 : (hasNameId16 ? entry->name_id_16() : entry->name_id_8());
                        const UINT32 nameSize = hasNameString ? sizeof(UINT8) + (UINT32)nameString.size()
                                                              : (hasNameId16 ? sizeof(UINT16) : sizeof(UINT8));
                        const UINT32 headerSize = sizeof(DVAR_ENTRY_HEADER)
                            + (hasGuid ? sizeof(EFI_GUID) : 0)
                            + nameSize
                            + (hasDataSize16 ? sizeof(UINT16) : sizeof(UINT8));
                        const UINT32 bodySize = hasDataSize16 ? entry->len_data_16() : entry->len_data_8();
                        const UINT32 entrySize = headerSize + bodySize;
                        header = dvar.mid(entryOffset, headerSize);
                        body = dvar.mid(entryOffset + headerSize, bodySize);

                        UString text = hasNameString ? uFromLatin1(nameString.c_str(), nameString.size())
                                                     : usprintf("%X", nameId);
                        info = usprintf("State: %02Xh\nFlags: %02Xh\nType: %02Xh\nNamespace ID: %Xh\n",
                                        entry->state(), entry->flags(), entry->type(), entry->namespace_id())
                            + (hasNameString ? UString("Name: ") + text + UString("\n")
                                             : usprintf("Name ID: %Xh\n", nameId));
                        name.clear();

                        // State of a variable with a NamespaceGuid only applies to its name, not to the GUID, so
                        // this kind of variables with deleted state still needs to be shown as valid
                        UINT8 subtype = hasNameString ? Subtypes::NameStringDvarEntry : Subtypes::NameIdDvarEntry;
                        if (hasGuid) {
                            subtype = Subtypes::NamespaceGuidDvarEntry;
                            const std::string guidBytes = entry->namespace_guid();
                            const EFI_GUID guid =
                                readUnaligned(reinterpret_cast<const EFI_GUID*>(guidBytes.c_str()));
                            name = guidToUString(guid);
                            info += UString("Namespace GUID: ") + guidToUString(guid, false);
                            guidMap.insert(std::pair<UINT8, EFI_GUID>(entry->namespace_id(), guid));
                        }

                        // Mark entries without a GUID that are not stored as Invalid
                        if (!hasGuid
                            && (entry->state() == DVAR_ENTRY_STATE_STORING
                                || entry->state() == DVAR_ENTRY_STATE_DELETING
                                || entry->state() == DVAR_ENTRY_STATE_DELETED)) {
                            subtype = Subtypes::InvalidDvarEntry;
                            name = UString("Invalid");
                            text.clear();
                        }

                        // Add tree item
                        model->addItem(entryOffset, Types::DellDvarEntry, subtype, name, text, info, header, body,
                                       UByteArray(), Fixed, headerIndex);

                        entryOffset += entrySize;
                    }
                }

                // Reparse all variables without a GUID to detect invalid ones and name the valid ones
                for (int i = 0; i < model->rowCount(headerIndex); i++) {
                    UModelIndex current = headerIndex.model()->index(i, 0, headerIndex);

                    if (model->subtype(current) == Subtypes::NameIdDvarEntry
                        || model->subtype(current) == Subtypes::NameStringDvarEntry) {
                        UByteArray header = model->header(current);
                        DVAR_ENTRY_HEADER nameIdHeader;
                        if (!ByteReader(header).read(0, nameIdHeader))
                            continue;
                        UINT8 id = 0xFF - nameIdHeader.NamespaceIdC;
                        UString guid;
                        if (guidMap.count(id))
                            guid = guidToUString(guidMap[id]);

                        // Check for variable validity
                        if (guid.isEmpty()) { // Guid not found
                            model->setName(current, UString("Invalid"));
                            model->setText(current, UString());
                            msgError(DvarMessages::NamespaceGuidInvalid,
                                     itemSubtypeToUString(Types::DellDvarEntry, model->subtype(current))
                                         + UString(" variable with invalid namespace GUID"),
                                     current);
                        }
                        else { // Variable is OK, rename it
                            model->setName(current, guid);
                            model->addInfo(current,
                                           UString("Namespace GUID: ") + guidToUString(guidMap[id], false));
                        }
                    }
                }
            }
            catch (...) {
                // Parsing failed, need to add the candidate as Padding
                UByteArray padding = data.mid(itemOffset, itemSize);

                // Add tree item
                addPadding(model, headerSize + itemOffset, padding, index);
            }
        }
        else if (itemType == Types::VssStore || itemType == Types::Vss2Store || itemType == Types::FdcStore) {
            // The NVRAM parser adds the store, or padding and a message when it can't be parsed after all
            (void)nvramParser->parseNvramVolumeBody(index, 0, areaOffset + itemOffset, itemSize);
        }
        else {
            return U_UNKNOWN_ITEM_TYPE;
        }

        // Go to next item
        if (model->rowCount(index) > 0)
            reportFirstPassProgress(model->index(model->rowCount(index) - 1, 0, index));
        prevItemOffset = itemOffset;
        prevItemSize = itemSize;
        prevItemType = itemType;
        result = findNextRawAreaItem(index, data, itemOffset + prevItemSize, itemType, itemOffset, itemSize,
                                     itemAltSize, false, &coveredEnd);

        // Silence value not used after assignment warning
        (void)prevItemType;
    }

    // Padding at the end of raw area
    itemOffset = prevItemOffset + prevItemSize;
    if ((UINT32)data.size() > itemOffset) {
        UByteArray padding = data.mid(itemOffset);

        // Add tree item
        addRawAreaPadding(headerSize + itemOffset, padding, index);
    }

    if (onlyMovableItems)
        restoreAncestorStates(ancestorStates);
    parseSplitPartitions(splitPartitions);
    return U_SUCCESS;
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
             || (guid == ZERO_GUID && isZeroGuidMicrocodeVolume(volume, volumeHeader.HeaderLength))) {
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
    if (hasExtendedHeader) {
        info += usprintf("\nExtended header size: %Xh (%u)\nVolume GUID: ", extendedHeader.ExtHeaderSize,
                         extendedHeader.ExtHeaderSize)
            + guidToUString(extendedHeader.FvName, false);
        name = guidToUString(extendedHeader.FvName); // Replace FFS GUID with volume GUID
    }

    // Add text
    UString text;
    if (hasAppleCrc32)
        text += UString("AppleCRC32");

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

    // Show messages
    if (isUnknown)
        msgWarning(VolumeMessages::FileSystemUnknown,
                   UString("Unknown file system ") + guidToUString(volumeHeader.FileSystemGuid), index);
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

bool FfsParser::intelMicrocodeHeaderValid(const INTEL_MICROCODE_HEADER* ucodeHeader)
{
    // Check data size to be multiple of 4 and less than 0x1000000
    if (ucodeHeader->DataSize % 4 != 0 || ucodeHeader->DataSize > 0xFFFFFF) {
        return false;
    }

    // Check TotalSize to be a multiple of 400h, as the Intel SDM requires and real updates have (0 is the form of
    // DataSize 0), greater or equal than DataSize and less than 0x1000000
    if (ucodeHeader->TotalSize % 0x400 != 0
        || ucodeHeader->TotalSize < ucodeHeader->DataSize
        || ucodeHeader->TotalSize > 0xFFFFFF) {
        return false;
    }

    // Check date to be sane
    // Check day to be in 0x01-0x09, 0x10-0x19, 0x20-0x29, 0x30-0x31
    if (ucodeHeader->DateDay < 0x01
        || (ucodeHeader->DateDay > 0x09 && ucodeHeader->DateDay < 0x10)
        || (ucodeHeader->DateDay > 0x19 && ucodeHeader->DateDay < 0x20)
        || (ucodeHeader->DateDay > 0x29 && ucodeHeader->DateDay < 0x30)
        || ucodeHeader->DateDay > 0x31) {
        return false;
    }
    // Check month to be in 0x01-0x09, 0x10-0x12
    if (ucodeHeader->DateMonth < 0x01
        || (ucodeHeader->DateMonth > 0x09 && ucodeHeader->DateMonth < 0x10)
        || ucodeHeader->DateMonth > 0x12) {
        return false;
    }
    // Check year to be in 0x1990-0x1999, 0x2000-0x2009, 0x2010-0x2019, 0x2020-0x2029, 0x2030-0x2039, 0x2040-0x2049
    if (ucodeHeader->DateYear < 0x1990
        || (ucodeHeader->DateYear > 0x1999 && ucodeHeader->DateYear < 0x2000)
        || (ucodeHeader->DateYear > 0x2009 && ucodeHeader->DateYear < 0x2010)
        || (ucodeHeader->DateYear > 0x2019 && ucodeHeader->DateYear < 0x2020)
        || (ucodeHeader->DateYear > 0x2029 && ucodeHeader->DateYear < 0x2030)
        || (ucodeHeader->DateYear > 0x2039 && ucodeHeader->DateYear < 0x2040)
        || ucodeHeader->DateYear > 0x2049) {
        return false;
    }
    // Check HeaderType to be 1.
    if (ucodeHeader->HeaderType != 1) {
        return false;
    }
    // Check LoaderRevision to be 1.
    if (ucodeHeader->LoaderRevision != 1) {
        return false;
    }

    return true;
}

bool FfsParser::amdMicrocodeHeaderValid(const AMD_MICROCODE_HEADER* ucodeHeader)
{
    UINT8 DateDay = amdMicrocodeGetDay(ucodeHeader);
    UINT8 DateMonth = amdMicrocodeGetMonth(ucodeHeader);
    UINT16 DateYear = amdMicrocodeGetYear(ucodeHeader);

    // Check day to be in 0x01-0x09, 0x10-0x19, 0x20-0x29, 0x30-0x31
    if (DateDay < 0x01
        || (DateDay > 0x09 && DateDay < 0x10)
        || (DateDay > 0x19 && DateDay < 0x20)
        || (DateDay > 0x29 && DateDay < 0x30)
        || DateDay > 0x31) {
        return FALSE;
    }

    // Check month to be in 0x01-0x09, 0x10-0x12
    if (DateMonth < 0x01 || (DateMonth > 0x09 && DateMonth < 0x10) || DateMonth > 0x12) {
        return FALSE;
    }

    // Check year to be in 0x2001-0x2009, 0x2010-0x2019, 0x2020-0x2029
    if (DateYear < 0x2001
        || (DateYear > 0x2009 && DateYear < 0x2010)
        || (DateYear > 0x2019 && DateYear < 0x2020)
        || (DateYear > 0x2029)) {
        return FALSE;
    }

    UINT32 microcodeDataLen = amdMicrocodeGetDataSize(ucodeHeader);
    UINT32 cpuId = amdMicrocodeGetCpuId(ucodeHeader);

    if (cpuId == 0x00000F00 && microcodeDataLen != 0x10 && microcodeDataLen != 0x20) {
        return FALSE;
    }

    if (((ucodeHeader->LoaderID >> 8) & 0xFF) != 0x80) {
        return FALSE;
    }

    if (ucodeHeader->NorthBridgeVEN_ID != 0x0000 && ucodeHeader->NorthBridgeVEN_ID != 0x1022) {
        return FALSE;
    }

    if (ucodeHeader->SouthBridgeVEN_ID != 0x0000 && ucodeHeader->SouthBridgeVEN_ID != 0x1022) {
        return FALSE;
    }

    if (ucodeHeader->BiosApiRevision != 0x00 && ucodeHeader->BiosApiRevision != 0x01) {
        return FALSE;
    }

    if (ucodeHeader->LoadControl > 0x0F && ucodeHeader->LoadControl != 0xAA) {
        return FALSE;
    }

    return TRUE;
}

// The data of a LENV record as text when it is all printable, or as the fields of software licensing data when
// it has their layout. Nothing else in a record tells what its data means
static UString lenvRecordData(const UByteArray & data)
{
    MSDM_DATA msdm;
    if (data.size() == sizeof(MSDM_DATA)
        && ByteReader(data).read(0, msdm)
        && msdm.Version == 1
        && msdm.Reserved == 0
        && msdm.DataType == 1
        && msdm.DataReserved == 0
        && msdm.DataLength == MSDM_DATA_KEY_LENGTH)
        return usprintf("\nLicensing data version: %u\nLicensing data type: %u\nLicensing data length: %Xh (%u)",
                        msdm.Version, msdm.DataType, msdm.DataLength, msdm.DataLength)
            + UString("\nProduct key: ")
            + paddedString(msdm.Data, MSDM_DATA_KEY_LENGTH);

    for (int i = 0; i < data.size(); i++) {
        if (data.at(i) < 0x20 || data.at(i) >= 0x7F)
            return UString();
    }
    return data.isEmpty() ? UString() : UString("\nText: ") + paddedString(data.constData(), (UINT32)data.size());
}

// A copy of a Lenovo LENV store keeps its records XORed with the key in its header. The decoded records are the
// copy's uncompressed data, so they are items of decoded bytes, as those of decompressed data are
USTATUS FfsParser::parseLenvStore(const UByteArray & store, const UINT32 localOffset, const UModelIndex & parent)
{
    LENV_STORE_HEADER header;
    if (!ByteReader(store).read(0, header))
        return U_INVALID_STORE;
    const UByteArray body = store.mid(sizeof(LENV_STORE_HEADER));
    UINT16 checksum = 0;
    for (int i = 0; i < body.size(); i++)
        checksum = (UINT16)(checksum + (UINT8)body.at(i));

    // A store never written has a header of zeros and an erased body, and no checksum
    const bool empty = header.Sequence == 0
        && header.RecordCount == 0
        && header.Reserved == 0
        && header.Key == 0
        && header.Checksum == 0
        && isUniformByte(body, 0xFF);
    UString info = usprintf("Sequence: %Xh\nRecord count: %u\nReserved: %02Xh\nXOR key: %02Xh\nChecksum: %04Xh",
                            header.Sequence, header.RecordCount, header.Reserved, header.Key, header.Checksum);
    if (empty)
        info += UString(", the store is empty");
    else if (checksum == header.Checksum)
        info += UString(", valid");
    else
        info += usprintf(", invalid, should be %04Xh", checksum);
    const UModelIndex index =
        model->addItem(localOffset, Types::DirectoryTable, Subtypes::LenvStore, UString("LENV store"), UString(),
                       info, store.left(sizeof(LENV_STORE_HEADER)), body, UByteArray(), Fixed, parent);
    if (empty) {
        model->addItem(sizeof(LENV_STORE_HEADER), Types::FreeSpace, 0, UString("Free space"), UString(), UString(),
                       UByteArray(), body, UByteArray(), Fixed, index);
        return U_SUCCESS;
    }
    if (checksum != header.Checksum)
        msgError(LenvMessages::ChecksumInvalid, UString("LENV store checksum is invalid"), index);

    UByteArray decoded = body;
    for (UINT32 i = 0; i < (UINT32)decoded.size(); i++)
        decoded[i] = (char)(decoded[i] ^ header.Key);
    model->setUncompressedData(index, decoded);
    model->setCompressed(index, true);

    // Records follow each other up to a zero GUID, and zeros fill the rest of the copy
    const ByteReader reader(decoded);
    UINT32 offset = 0;
    UINT32 count = 0;
    bool fits = true;
    LENV_RECORD_HEADER record;
    while (reader.read(offset, record) && !isUniformByte(decoded.mid(offset, sizeof(EFI_GUID)), 0)) {
        if (record.DataSize > (UINT64)decoded.size() - offset - sizeof(LENV_RECORD_HEADER)) {
            msgError(LenvMessages::RecordTooBig,
                     usprintf("LENV record at %Xh doesn't fit in the store",
                              (UINT32)sizeof(LENV_STORE_HEADER) + offset),
                     index);
            fits = false;
            break;
        }
        const UINT32 dataSize = (UINT32)record.DataSize;
        const UByteArray data = decoded.mid(offset + sizeof(LENV_RECORD_HEADER), dataSize);
        const UString recordInfo = UString("GUID: ")
            + guidToUString(record.Guid, false)
            + usprintf("\nData size: %Xh (%u)", dataSize, dataSize)
            + lenvRecordData(data);
        model->addItem(sizeof(LENV_STORE_HEADER) + offset, Types::DirectoryTableEntry, Subtypes::LenvStore,
                       guidToUString(record.Guid), UString(), recordInfo,
                       decoded.mid(offset, sizeof(LENV_RECORD_HEADER)), data, UByteArray(), Fixed, index);
        offset += sizeof(LENV_RECORD_HEADER) + dataSize;
        count++;
    }
    if (fits && count != header.RecordCount)
        msgError(LenvMessages::RecordCountDiffers,
                 usprintf("LENV store holds %u records, its header counts %u", count, header.RecordCount), index);

    if (offset < (UINT32)decoded.size()) {
        const UByteArray rest = decoded.mid(offset);
        if (fits && isUniformByte(rest, 0))
            model->addItem(sizeof(LENV_STORE_HEADER) + offset, Types::FreeSpace, 0, UString("Free space"),
                           UString(), UString(), UByteArray(), rest, UByteArray(), Fixed, index);
        else
            addPadding(model, sizeof(LENV_STORE_HEADER) + offset, rest, index);
    }
    return U_SUCCESS;
}

// Whether an NSDB store lies at offset: its two sizes are the same and fit, and its first record holds a variable
// store of the record's size. The other records are checked when they are parsed
static bool isNsdbStore(const UByteArray & data, const UINT32 offset)
{
    const ByteReader reader(data);
    NSDB_STORE_HEADER header;
    if (!reader.read(offset, header)
        || header.Signature != NSDB_STORE_SIGNATURE
        || header.Length != header.MaxLength
        || !reader.fits(offset, header.Length))
        return false;

    const UINT64 recordOffset = (UINT64)offset + sizeof(NSDB_STORE_HEADER);
    NSDB_RECORD_HEADER record;
    VSS2_VARIABLE_STORE_HEADER settings;
    if (!reader.read(recordOffset, record)
        || record.HeaderSize != NSDB_RECORD_HEADER_SIZE
        || (UINT64)sizeof(NSDB_STORE_HEADER) + record.DataSize > header.Length
        || !reader.read(recordOffset + sizeof(NSDB_RECORD_HEADER), settings)
        || (UINT64)settings.Size + sizeof(NSDB_RECORD_HEADER) != record.DataSize)
        return false;
    const UByteArray guid(reinterpret_cast<const char*>(&settings.Signature), sizeof(EFI_GUID));
    return guid == NVRAM_FDC_STORE_GUID || guid == NVRAM_VSS2_AUTH_VAR_KEY_DATABASE_GUID;
}

// A variable of an NSDB store's first record: the size of its data, and its name for the changes that quote it
struct NsdbVariable {
    UINT32 size;
    UString name;
};

// The changes an NSDB record makes to the first one's variable store, as a line each: the offset in the store, the
// new byte, and the variable whose data holds the offset
static UString nsdbChanges(const UByteArray & data, const std::map<UINT32, NsdbVariable> & variables)
{
    UString text = usprintf("\nChanges: %u", (UINT32)data.size() / (UINT32)sizeof(UINT32));
    const ByteReader reader(data);
    UINT32 change = 0;
    for (UINT32 i = 0; reader.read(i, change); i += sizeof(UINT32)) {
        const UINT32 offset = change & 0xFFFFFF;
        text += usprintf("\n%Xh: %02Xh", offset, change >> 24);
        std::map<UINT32, NsdbVariable>::const_iterator variable = variables.upper_bound(offset);
        if (variable == variables.begin())
            continue;
        --variable;
        if (offset - variable->first < variable->second.size)
            text += UString(" (") + variable->second.name + usprintf(", offset %Xh)", offset - variable->first);
    }
    return text;
}

// An NSDB store is a table with the records as its entries. The first record's variables are items, and the
// changes of the others are listed in their info, each with the variable it changes
USTATUS FfsParser::parseNsdbStore(const UByteArray & store, const UINT32 localOffset, const UModelIndex & parent)
{
    const ByteReader reader(store);
    NSDB_STORE_HEADER header;
    if (!isNsdbStore(store, 0) || !reader.read(0, header))
        return U_INVALID_STORE;

    // The records are found first, so the store's info can count them
    std::vector<UINT32> offsets;
    UINT32 offset = sizeof(NSDB_STORE_HEADER);
    NSDB_RECORD_HEADER record;
    while (reader.read(offset, record)
           && record.HeaderSize == NSDB_RECORD_HEADER_SIZE
           && record.DataSize >= sizeof(NSDB_RECORD_HEADER)
           && reader.fits(offset, record.DataSize)
           && (offsets.empty() || (record.DataSize - sizeof(NSDB_RECORD_HEADER)) % sizeof(UINT32) == 0)) {
        offsets.push_back(offset);
        offset = (UINT32)std::min(ALIGN8((UINT64)offset + record.DataSize), (UINT64)store.size());
    }

    const UString info =
        usprintf("Length: %Xh (%u)\nMax length: %Xh (%u)\nReserved: %Xh\nRecords: %u", header.Length,
                 header.Length, header.MaxLength, header.MaxLength, header.Reserved, (UINT32)offsets.size());
    const ItemFixedState fixed = fixedStateInRawArea(model, parent);
    const UModelIndex index = model->addItem(
        localOffset, Types::DirectoryTable, Subtypes::NsdbStore, UString("NSDB store"), UString(), info,
        store.left(sizeof(NSDB_STORE_HEADER)), store.mid(sizeof(NSDB_STORE_HEADER)), UByteArray(), fixed, parent);

    // The variables of the first record, by the offset their data starts at in its store. Every change repeats the
    // name of its variable, so a long one is cut, or a small image could take gigabytes of text
    const int maxNameLength = 64;
    std::map<UINT32, NsdbVariable> variables;
    for (size_t i = 0; i < offsets.size(); i++) {
        (void)reader.read(offsets[i], record);
        const UByteArray data =
            store.mid(offsets[i] + sizeof(NSDB_RECORD_HEADER), record.DataSize - sizeof(NSDB_RECORD_HEADER));
        UString recordInfo = usprintf("Data size: %Xh (%u)\nSKU ID: %" PRIX64 "h\nDefault ID: %Xh",
                                      record.DataSize, record.DataSize, record.SkuId, record.DefaultId);
        if (i > 0)
            recordInfo += nsdbChanges(data, variables);
        const UModelIndex recordIndex = model->addItem(
            offsets[i], Types::DirectoryTableEntry, Subtypes::NsdbStore,
            usprintf("SKU %" PRIX64 "h, default %Xh", record.SkuId, record.DefaultId), UString(), recordInfo,
            store.mid(offsets[i], sizeof(NSDB_RECORD_HEADER)), data, UByteArray(), fixed, index);
        const UINT32 recordEnd = offsets[i] + record.DataSize;
        const UINT32 nextRecord = i + 1 < offsets.size() ? offsets[i + 1] : offset;
        if (nextRecord > recordEnd)
            model->setAlignmentBytes(recordIndex, store.mid(recordEnd, nextRecord - recordEnd));
        if (i > 0)
            continue;

        // The NVRAM parser takes its stores for ones at a fixed place, but this one is only a copy to start from
        const std::vector<AncestorState> ancestorStates = saveAncestorStates(recordIndex);
        (void)nvramParser->parseNvramVolumeBody(recordIndex);
        restoreAncestorStates(ancestorStates);
        const UModelIndex settings = model->index(0, 0, recordIndex);
        for (int j = 0; settings.isValid() && j < model->rowCount(settings); j++) {
            const UModelIndex variable = model->index(j, 0, settings);
            if (model->type(variable) != Types::VssEntry || model->text(variable).isEmpty())
                continue;
            UString name = model->text(variable);
            if (name.length() > maxNameLength)
                name = name.left(maxNameLength) + UString("...");
            const NsdbVariable facts = { model->bodySize(variable), name };
            variables[model->offset(variable) + model->headerSize(variable)] = facts;
        }
    }

    if (offset < (UINT32)store.size()) {
        msgError(NsdbMessages::RecordInvalid, usprintf("NSDB record at %Xh is invalid", offset), index);
        addPadding(model, offset, store.mid(offset), index);
    }
    return U_SUCCESS;
}

// Reads HP's ROM layout table from size bytes at offset: the signature, then entries up to one of zeros, which
// is left out. Without the zero entry, the entries end with the last whole one that fits
static bool hpRomLayoutEntries(const UByteArray & data, const UINT32 offset, const UINT32 size,
                               std::vector<HP_ROM_LAYOUT_ENTRY> & entries, bool & terminated)
{
    entries.clear();
    terminated = false;
    if (size < HP_ROM_LAYOUT_SIGNATURE_SIZE
        || (UINT64)offset + size > (UINT64)data.size()
        || data.mid(offset, HP_ROM_LAYOUT_SIGNATURE_SIZE)
            != UByteArray(HP_ROM_LAYOUT_SIGNATURE, HP_ROM_LAYOUT_SIGNATURE_SIZE))
        return false;
    const ByteReader reader(data);
    for (UINT32 at = HP_ROM_LAYOUT_SIGNATURE_SIZE; size - at >= sizeof(HP_ROM_LAYOUT_ENTRY);
         at += sizeof(HP_ROM_LAYOUT_ENTRY)) {
        HP_ROM_LAYOUT_ENTRY entry;
        (void)reader.read(offset + at, entry);
        if (entry.Type == 0 && entry.Address == 0 && entry.Size == 0 && entry.Reserved == 0) {
            terminated = true;
            break;
        }
        entries.push_back(entry);
    }
    return true;
}

// HP's ROM layout file names the flash regions of the image by type, address and size. The addresses are
// references, added once the image's place in the address space is known
USTATUS FfsParser::parseHpRomLayout(const UModelIndex & index)
{
    const UByteArray body = model->body(index);
    std::vector<HP_ROM_LAYOUT_ENTRY> entries;
    bool terminated = false;
    if (!hpRomLayoutEntries(body, 0, (UINT32)body.size(), entries, terminated))
        return U_INVALID_PARAMETER;

    model->setText(index, UString("HP ROM layout"));
    // In an AMD image the addresses are those the PSP reads the flash at, as in its directories
    UINT8 encoding = ReferenceEncodings::PhysicalAddress;
    for (UModelIndex parent = model->parent(index); parent.isValid(); parent = model->parent(parent)) {
        if (model->type(parent) == Types::Image && model->subtype(parent) == Subtypes::AmdImage)
            encoding = ReferenceEncodings::AmdPhysicalAddress;
    }
    const UINT32 entriesSize = (UINT32)entries.size() * sizeof(HP_ROM_LAYOUT_ENTRY);
    const UINT32 tailSize = terminated ? sizeof(HP_ROM_LAYOUT_ENTRY) : 0;
    const UModelIndex tableIndex = model->addItem(
        model->headerSize(index), Types::DirectoryTable, Subtypes::HpRomLayout, UString("HP ROM layout table"),
        UString(), usprintf("Entry count: %u", (UINT32)entries.size()), body.left(HP_ROM_LAYOUT_SIGNATURE_SIZE),
        body.mid(HP_ROM_LAYOUT_SIGNATURE_SIZE, entriesSize),
        body.mid(HP_ROM_LAYOUT_SIGNATURE_SIZE + entriesSize, tailSize), Movable, index);
    for (size_t i = 0; i < entries.size(); i++) {
        const HP_ROM_LAYOUT_ENTRY & entry = entries[i];
        const UINT32 entryOffset = HP_ROM_LAYOUT_SIGNATURE_SIZE + (UINT32)i * sizeof(HP_ROM_LAYOUT_ENTRY);
        const UString info = usprintf("Type: %02Xh\nAddress: %08Xh\nSize: %Xh (%u)\nReserved: %08Xh", entry.Type,
                                      entry.Address, entry.Size, entry.Size, entry.Reserved);
        const UModelIndex entryIndex = model->addItem(
            entryOffset, Types::DirectoryTableEntry, Subtypes::HpRomLayout, usprintf("Type %02Xh", entry.Type),
            UString(), info, body.mid(entryOffset, sizeof(HP_ROM_LAYOUT_ENTRY)), UByteArray(), UByteArray(),
            Movable, tableIndex);
        deferReference(entryIndex, offsetof(HP_ROM_LAYOUT_ENTRY, Address), sizeof(entry.Address), entry.Address,
                       encoding);
    }
    if (!terminated)
        msgWarning(HpMessages::RomLayoutWithoutEnd, UString("HP ROM layout table has no zero entry at its end"),
                   tableIndex);

    const UINT32 tableSize = HP_ROM_LAYOUT_SIGNATURE_SIZE + entriesSize + tailSize;
    if (tableSize < (UINT32)body.size())
        addPadding(model, model->headerSize(index) + tableSize, body.mid(tableSize), index);
    return U_SUCCESS;
}

// The size of the FIT at the given offset, or 0 if there is none. The signature stands in code that searches for a
// FIT as well. The checksum proves nothing: real tables have it wrong, or say that they have none
static UINT32 fitTableSize(const UByteArray & data, const UINT32 offset)
{
    const ByteReader reader(data);
    INTEL_FIT_ENTRY header;
    std::vector<INTEL_FIT_ENTRY> entries;
    if (!reader.read(offset, header)
        || header.Address != INTEL_FIT_SIGNATURE
        || header.Version != INTEL_FIT_HEADER_VERSION
        || header.Type != INTEL_FIT_TYPE_HEADER
        || header.Size < 2
        || header.Size > INTEL_FIT_MAX_ITEM_ENTRIES
        || !reader.readArray(offset, header.Size, entries)) {
        return 0;
    }
    // Only the first entry is a header
    for (size_t i = 1; i < entries.size(); i++) {
        if (entries[i].Type == INTEL_FIT_TYPE_HEADER)
            return 0;
    }
    return (UINT32)(entries.size() * sizeof(INTEL_FIT_ENTRY));
}

// The table shows what its bytes say. What its entries lead to is found once the image's place in the address
// space is known, and is added to the items of the entries then
USTATUS FfsParser::parseFitTable(const UByteArray & table, const UINT32 localOffset, const UModelIndex & parent)
{
    std::vector<INTEL_FIT_ENTRY> entries;
    if (!ByteReader(table).readArray(0, table.size() / sizeof(INTEL_FIT_ENTRY), entries) || entries.empty())
        return U_INVALID_FIT;

    UString info = usprintf("Entry count: %u\nVersion: %04Xh\nChecksum: %02Xh", (UINT32)entries.size() - 1,
                            entries[0].Version, entries[0].Checksum);
    const UINT8 sum = calculateChecksum8(reinterpret_cast<const UINT8*>(table.constData()), (UINT32)table.size());
    if (!entries[0].ChecksumValid)
        info += UString(", not used");
    else if (sum == 0)
        info += UString(", valid");
    else
        info += usprintf(", invalid, should be %02Xh", (UINT8)(entries[0].Checksum + sum));
    const ItemFixedState fixed = fixedStateInRawArea(model, parent);
    const UModelIndex index = model->addItem(localOffset, Types::DirectoryTable, Subtypes::FitTable,
                                             UString("FIT"), UString(), info, table.left(sizeof(INTEL_FIT_ENTRY)),
                                             table.mid(sizeof(INTEL_FIT_ENTRY)), UByteArray(), fixed, parent);
    for (size_t i = 1; i < entries.size(); i++) {
        const INTEL_FIT_ENTRY & entry = entries[i];
        const UINT32 entryOffset = (UINT32)(i * sizeof(INTEL_FIT_ENTRY));
        // Version 0 policies hold an index and the I/O ports to reach it in place of the address
        const bool indexIo = entry.Version == 0
            && (entry.Type == INTEL_FIT_TYPE_TXT_POLICY || entry.Type == INTEL_FIT_TYPE_TPM_POLICY);
        info = usprintf("Type: %02Xh\n", (UINT32)entry.Type)
            + UString(indexIo ? "Index and I/O ports" : "Address")
            + usprintf(": %016" PRIX64 "h\nSize: %Xh (%u)\nVersion: %04Xh\nChecksum: %02Xh", entry.Address,
                       (UINT32)entry.Size, (UINT32)entry.Size, entry.Version, entry.Checksum);
        if (!entry.ChecksumValid)
            info += UString(", not used");
        model->addItem(entryOffset, Types::DirectoryTableEntry, Subtypes::FitTable,
                       fitEntryTypeToUString(entry.Type), UString(), info,
                       table.mid(entryOffset, sizeof(INTEL_FIT_ENTRY)), UByteArray(), UByteArray(), fixed, index);
    }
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
        if (fitTableSize(table, 0) != 0)
            (void)parseFitTable(table, headerSize + i->first, index);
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
    if (!nvramMeFitParsing || model->rowCount(index) != 0)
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
    for (int offset = (int)body.indexOf(fitSignature); offset >= 0;
         offset = (int)body.indexOf(fitSignature, offset + 1)) {
        size = fitTableSize(body, (UINT32)offset);
        if (size != 0)
            tables[(UINT32)offset] = size;
    }
    splitExecutable(index, tables);
}

// Some vendors keep the FIT in the data of an executable without a BIOS info table. The FIT pointer leads there
void FfsParser::splitExecutableAtFit()
{
    const UINT64 fitBase = (UINT64)imageState.fitPointer - imageState.addressDiff;
    if (!nvramMeFitParsing
        || imageState.fitPointer < imageState.addressDiff
        || fitBase >= (UINT64)openedImage.size())
        return;
    const UModelIndex index = model->findByBase((UINT32)fitBase);
    const bool executable = model->type(index) == Types::ExecutableImage
        || (model->type(index) == Types::Section
            && (model->subtype(index) == EFI_SECTION_PE32 || model->subtype(index) == EFI_SECTION_TE));
    const UINT32 headerSize = model->headerSize(index);
    if (!executable || model->rowCount(index) != 0 || fitBase < (UINT64)model->base(index) + headerSize)
        return;

    const UINT32 offset = (UINT32)fitBase - model->base(index) - headerSize;
    const UINT32 size = fitTableSize(model->body(index), offset);
    if (size == 0)
        return;
    std::map<UINT32, UINT32> tables;
    tables[offset] = size;
    splitExecutable(index, tables);
}

// The size of the ACM at the given offset, or 0 if there is none. Its header has no signature, so its type, vendor
// and version have to be known, and its sizes have to fit into each other
static UINT32 intelAcmSize(const UByteArray & data, const UINT32 offset)
{
    const ByteReader reader(data);
    INTEL_ACM_HEADER header;
    if (!reader.read(offset, header)
        || header.ModuleType != INTEL_ACM_MODULE_TYPE
        || header.ModuleVendor != INTEL_ACM_VENDOR
        || (header.ModuleSubtype != INTEL_ACM_SUBTYPE_TXT
            && header.ModuleSubtype != INTEL_ACM_SUBTYPE_STARTUP
            && header.ModuleSubtype != INTEL_ACM_SUBTYPE_BOOT_GUARD)
        || (header.HeaderVersion != INTEL_ACM_HEADER_VERSION_0_0
            && header.HeaderVersion != INTEL_ACM_HEADER_VERSION_3_0
            && header.HeaderVersion != INTEL_ACM_HEADER_VERSION_4_0
            && header.HeaderVersion != INTEL_ACM_HEADER_VERSION_5_4)) {
        return 0;
    }
    const UINT64 headerSize = (UINT64)header.HeaderSize * sizeof(UINT32);
    const UINT64 moduleSize = (UINT64)header.ModuleSize * sizeof(UINT32);
    if (header.KeySize == 0
        || headerSize < sizeof(INTEL_ACM_HEADER) + 2 * (UINT64)header.KeySize * sizeof(UINT32)
        || moduleSize < headerSize + (UINT64)header.ScratchSpaceSize * sizeof(UINT32)
        || !reader.fits(offset, moduleSize)) {
        return 0;
    }
    return (UINT32)moduleSize;
}

// Where the key signature at the given offset ends, or 0 if there is none. The key and the signature made with it
// have to be of the same size
static UINT64 bootGuardKeySignatureEnd(const ByteReader & reader, const UINT64 offset)
{
    INTEL_BOOT_GUARD_KEY_HEADER key;
    INTEL_BOOT_GUARD_SIGNATURE_HEADER signature;
    if (!reader.read(offset, key)
        || key.Version != INTEL_BOOT_GUARD_KEY_VERSION
        || key.KeyVersion != INTEL_BOOT_GUARD_KEY_VERSION
        || (key.KeyAlgorithm != INTEL_BOOT_GUARD_KEY_ALGORITHM_RSA
            && key.KeyAlgorithm != INTEL_BOOT_GUARD_KEY_ALGORITHM_ECC)
        || key.KeySize == 0
        || key.KeySize % 8 != 0) {
        return 0;
    }
    const bool ecc = key.KeyAlgorithm == INTEL_BOOT_GUARD_KEY_ALGORITHM_ECC;
    const UINT32 numberSize = key.KeySize / 8;
    const UINT64 signatureOffset =
        offset + sizeof(key) + (ecc ? 2 * numberSize : (UINT32)sizeof(UINT32) + numberSize);
    if (!reader.read(signatureOffset, signature)
        || signature.Version != INTEL_BOOT_GUARD_KEY_VERSION
        || signature.KeySize != key.KeySize) {
        return 0;
    }
    const UINT64 end = signatureOffset + sizeof(signature) + (ecc ? 2 * numberSize : numberSize);
    return reader.fits(offset, end - offset) ? end : 0;
}

// An element of a Boot Policy, with its offset in the manifest
struct BootPolicyElement {
    UINT64 signature;
    UINT32 offset;
};

// The elements of the version 1.0 Boot Policy at the given offset, the last of which holds the key signature.
// Returns false if they don't lead to one. Only an element's contents tell where it ends
static bool bootPolicyV1Elements(const ByteReader & reader, const UINT64 start,
                                 std::vector<BootPolicyElement> & elements)
{
    UINT64 offset = start + sizeof(INTEL_BOOT_POLICY_V1_HEADER);
    for (UINT32 i = 0; i < INTEL_BOOT_POLICY_MAX_ELEMENTS; i++) {
        UINT64 signature = 0;
        if (!reader.read(offset, signature))
            return false;
        const BootPolicyElement element = { signature, (UINT32)(offset - start) };
        elements.push_back(element);
        if (signature == INTEL_BOOT_POLICY_PMSG_SIGNATURE)
            return true;
        if (signature == INTEL_BOOT_POLICY_IBBS_SIGNATURE) {
            UINT8 segments = 0;
            if (!reader.read(offset + INTEL_BOOT_POLICY_V1_SEGMENT_COUNT, segments))
                return false;
            offset += INTEL_BOOT_POLICY_V1_SEGMENT_COUNT
                + sizeof(segments)
                + (UINT64)segments * INTEL_BOOT_POLICY_V1_SEGMENT_SIZE;
        }
        else if (signature == INTEL_BOOT_POLICY_PMDA_SIGNATURE) {
            UINT32 version = 0, entries = 0;
            if (!reader.read(offset + INTEL_BOOT_POLICY_V1_PMDA_VERSION, version)
                || !reader.read(offset + INTEL_BOOT_POLICY_V1_PMDA_COUNT, entries)) {
                return false;
            }
            offset += INTEL_BOOT_POLICY_V1_PMDA_ENTRIES
                + (UINT64)entries
                    * (version == 1 ? INTEL_BOOT_POLICY_V1_PMDA_ENTRY_SIZE_1
                                    : INTEL_BOOT_POLICY_V1_PMDA_ENTRY_SIZE_2);
        }
        else {
            return false;
        }
    }
    return false;
}

// The same for a manifest of a later version, whose elements have to lead to the key signature its header names
static bool bootPolicyV2Elements(const ByteReader & reader, const UINT32 keySignatureOffset,
                                 std::vector<BootPolicyElement> & elements)
{
    UINT32 offset = sizeof(INTEL_BOOT_POLICY_V2_HEADER);
    for (UINT32 i = 0; i < INTEL_BOOT_POLICY_MAX_ELEMENTS && offset < keySignatureOffset; i++) {
        INTEL_BOOT_POLICY_V2_ELEMENT_HEADER header;
        if (!reader.read(offset, header))
            return false;
        const BootPolicyElement element = { header.Signature, offset };
        elements.push_back(element);
        if (header.Signature == INTEL_BOOT_POLICY_PMSG_SIGNATURE)
            return offset + sizeof(header) == keySignatureOffset;
        if (header.TotalSize < sizeof(header))
            return false;
        offset += header.TotalSize;
    }
    return false;
}

// The size of the Boot Guard manifest at the given offset, or 0 if there is none. Code that looks for manifests
// holds their signatures too, so a manifest has to end with a key signature
static UINT32 bootGuardManifestSize(const UByteArray & data, const UINT32 offset)
{
    const ByteReader reader(data);
    INTEL_BOOT_GUARD_MANIFEST_HEADER header;
    if (!reader.read(offset, header))
        return 0;
    if (header.Signature == INTEL_FSP_MANIFEST_SIGNATURE) {
        INTEL_FSP_MANIFEST_HEADER fspHeader;
        std::vector<FspComponent> components;
        if (!readFspManifest(reader, offset, fspHeader, components))
            return 0;
        const UINT64 end = bootGuardKeySignatureEnd(reader, offset + header.KeySignatureOffset);
        return end == 0 ? 0 : (UINT32)(end - offset);
    }
    const bool keyManifest = header.Signature == INTEL_KEY_MANIFEST_SIGNATURE;
    if (!keyManifest && header.Signature != INTEL_BOOT_POLICY_SIGNATURE)
        return 0;

    UINT64 keySignature = 0;
    if (header.Version >= INTEL_BOOT_GUARD_MANIFEST_VERSION_2) {
        const UINT32 fixedSize = keyManifest ? (UINT32)sizeof(INTEL_KEY_MANIFEST_V2_HEADER)
                                             : (UINT32)sizeof(INTEL_BOOT_POLICY_V2_HEADER);
        if (header.TotalSize != (keyManifest ? 0 : fixedSize) || header.KeySignatureOffset < fixedSize)
            return 0;
        keySignature = header.KeySignatureOffset;
    }
    else if (keyManifest) {
        INTEL_KEY_MANIFEST_V1_HEADER headerV1;
        if (!reader.read(offset, headerV1))
            return 0;
        keySignature = sizeof(headerV1) + headerV1.HashSize;
    }
    else {
        std::vector<BootPolicyElement> elements;
        if (bootPolicyV1Elements(reader, offset, elements))
            keySignature = elements.back().offset + INTEL_BOOT_POLICY_V1_ELEMENT_HEADER_SIZE;
    }
    const UINT64 end = keySignature == 0 ? 0 : bootGuardKeySignatureEnd(reader, offset + keySignature);
    return end == 0 ? 0 : (UINT32)(end - offset);
}

// Whether a manifest is the body of a raw file outside a volume. To the normal parse such files are data, and what
// one holds stays with it: the brute-force search, which finds the files, would miss one cut into pieces
static bool isBodyOfStrayFile(const UByteArray & data, const UINT32 offset, const UINT32 size)
{
    EFI_FFS_FILE_HEADER header;
    return offset >= sizeof(header)
        && readValidFileHeader(ByteReader(data), offset - sizeof(header), header)
        && header.Type == EFI_FV_FILETYPE_RAW
        && uint24ToUint32(header.Size) >= sizeof(header) + (UINT64)size;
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

// The items of the components show their main fields only, the Security tab tells the rest of those the FIT lists
USTATUS FfsParser::parseIntelAcm(const UByteArray & acm, const UINT32 localOffset, const UModelIndex & parent)
{
    INTEL_ACM_HEADER header;
    if (!ByteReader(acm).read(0, header))
        return U_INVALID_ACM;

    const UINT8 subtype = header.ModuleSubtype == INTEL_ACM_SUBTYPE_TXT ? Subtypes::TxtAcm
        : header.ModuleSubtype == INTEL_ACM_SUBTYPE_STARTUP             ? Subtypes::StartupAcm
                                                                        : Subtypes::BootGuardAcm;
    const UString info =
        usprintf("Header version: %08Xh\nChipset ID: %04Xh\nFlags: %04Xh\nDate: %02X.%02X.%04X\n"
                 "ACM SVN: %04Xh\nSE SVN: %04Xh\nEntry point: %08Xh",
                 header.HeaderVersion, header.ChipsetId, header.Flags, header.DateDay, header.DateMonth,
                 header.DateYear, header.AcmSvn, header.SeSvn, header.EntryPoint);
    const UINT32 headerSize = header.HeaderSize * (UINT32)sizeof(UINT32);
    model->addItem(localOffset, Types::IntelAcm, subtype, itemSubtypeToUString(Types::IntelAcm, subtype) + " ACM",
                   UString(), info, acm.left(headerSize), acm.mid(headerSize), UByteArray(),
                   fixedStateInRawArea(model, parent), parent);
    return U_SUCCESS;
}

static UString keyManifestInfo(const UINT8 version, const UINT8 kmVersion, const UINT8 kmSvn, const UINT8 kmId)
{
    return usprintf("Version: %02Xh\nKM version: %02Xh\nKM SVN: %02Xh\nKM ID: %02Xh", version, kmVersion, kmSvn,
                    kmId);
}

static UString bootPolicyInfo(const UINT8 version, const UINT8 revision, const UINT8 bpSvn, const UINT8 acmSvn,
                              const UINT16 nemDataSize)
{
    return usprintf("Version: %02Xh\nBPM revision: %02Xh\nBP SVN: %02Xh\nACM SVN: %02Xh\nNEM data size: %04Xh",
                    version, revision, bpSvn, acmSvn, nemDataSize);
}

static UString bootPolicyElementName(const UINT64 signature)
{
    switch (signature) {
        case INTEL_BOOT_POLICY_IBBS_SIGNATURE: return UString("IBB element");
        case INTEL_BOOT_POLICY_TXTS_SIGNATURE: return UString("TXT element");
        case INTEL_BOOT_POLICY_PCDS_SIGNATURE: return UString("Platform configuration data element");
        case INTEL_BOOT_POLICY_PFRS_SIGNATURE: return UString("PFR element");
        case INTEL_BOOT_POLICY_PMDA_SIGNATURE: return UString("Platform manufacturer data element");
        case INTEL_BOOT_POLICY_PMSG_SIGNATURE: return UString("Key signature");
    }
    return UString("Unknown element");
}

// The main fields of an element. The lists of ranges and hashes, the key and the signature are in the Security tab
static UString bootPolicyElementInfo(const UByteArray & data, const UINT64 signature, const bool version2)
{
    const ByteReader reader(data);
    UINT8 version = 0;
    (void)reader.read(sizeof(signature), version);
    UString info = UString("Structure ID: ")
        + visibleAsciiOrHex(reinterpret_cast<const UINT8*>(&signature), sizeof(signature))
        + usprintf("\nVersion: %02Xh", version);
    if (signature == INTEL_BOOT_POLICY_IBBS_SIGNATURE && version2) {
        INTEL_BOOT_POLICY_V2_IBBS ibbs;
        if (reader.read(0, ibbs))
            info += usprintf("\nSet number: %02Xh\nFlags: %08Xh", ibbs.SetNumber, ibbs.Flags);
    }
    else if (signature == INTEL_BOOT_POLICY_IBBS_SIGNATURE) {
        UINT32 flags = 0;
        UINT8 segments = 0;
        if (reader.read(INTEL_BOOT_POLICY_V1_IBBS_FLAGS, flags)
            && reader.read(INTEL_BOOT_POLICY_V1_SEGMENT_COUNT, segments))
            info += usprintf("\nFlags: %08Xh\nIBB segment count: %u", flags, segments);
    }
    else if (signature == INTEL_BOOT_POLICY_PMSG_SIGNATURE) {
        const UINT32 keyOffset = version2 ? (UINT32)sizeof(INTEL_BOOT_POLICY_V2_ELEMENT_HEADER)
                                          : INTEL_BOOT_POLICY_V1_ELEMENT_HEADER_SIZE;
        INTEL_BOOT_GUARD_KEY_HEADER key;
        INTEL_BOOT_GUARD_SIGNATURE_HEADER signatureHeader;
        if (!reader.read(keyOffset, key))
            return info;
        const bool ecc = key.KeyAlgorithm == INTEL_BOOT_GUARD_KEY_ALGORITHM_ECC;
        const UINT32 keySize = ecc ? 2 * key.KeySize / 8 : (UINT32)sizeof(UINT32) + key.KeySize / 8;
        if (reader.read(keyOffset + sizeof(key) + keySize, signatureHeader))
            info += usprintf("\nKey algorithm: %s\nKey size: %u bits\nSignature scheme: %04Xh\nHash algorithm: ",
                             ecc ? "ECC" : "RSA", key.KeySize, signatureHeader.Scheme)
                + hashTypeToUString(signatureHeader.HashAlgorithm);
    }
    return info;
}

USTATUS FfsParser::parseBootGuardManifest(const UByteArray & manifest, const UINT32 localOffset,
                                          const UModelIndex & parent)
{
    const ByteReader reader(manifest);
    INTEL_BOOT_GUARD_MANIFEST_HEADER header;
    INTEL_KEY_MANIFEST_V1_HEADER keyManifestV1;
    INTEL_KEY_MANIFEST_V2_HEADER keyManifestV2;
    INTEL_BOOT_POLICY_V1_HEADER bootPolicyV1;
    INTEL_BOOT_POLICY_V2_HEADER bootPolicyV2;
    // The smallest manifest is larger than each of these
    if (!reader.read(0, header)
        || !reader.read(0, keyManifestV1)
        || !reader.read(0, keyManifestV2)
        || !reader.read(0, bootPolicyV1)
        || !reader.read(0, bootPolicyV2)) {
        return U_INVALID_PARAMETER;
    }

    if (header.Signature == INTEL_FSP_MANIFEST_SIGNATURE) {
        INTEL_FSP_MANIFEST_HEADER fspHeader;
        if (!reader.read(0, fspHeader))
            return U_INVALID_PARAMETER;
        const UModelIndex index = model->addItem(
            localOffset, Types::BootGuardManifest, Subtypes::FspManifest, UString("Intel FSP boot manifest"),
            UString(), fspManifestInfo(fspHeader), manifest.left(sizeof(fspHeader)),
            manifest.mid(sizeof(fspHeader)), UByteArray(), fixedStateInRawArea(model, parent), parent);
        if (model->inImage(index) && fspManifests.size() < MAX_FSP_MANIFESTS)
            fspManifests.push_back(index);
        return U_SUCCESS;
    }

    const bool keyManifest = header.Signature == INTEL_KEY_MANIFEST_SIGNATURE;
    const bool version2 = header.Version >= INTEL_BOOT_GUARD_MANIFEST_VERSION_2;
    UString info;
    UINT32 headerSize = 0;
    if (keyManifest && version2) {
        headerSize = sizeof(keyManifestV2);
        info = keyManifestInfo(header.Version, keyManifestV2.KmVersion, keyManifestV2.KmSvn, keyManifestV2.KmId);
    }
    else if (keyManifest) {
        headerSize = sizeof(keyManifestV1);
        info = keyManifestInfo(header.Version, keyManifestV1.KmVersion, keyManifestV1.KmSvn, keyManifestV1.KmId);
    }
    else if (version2) {
        headerSize = sizeof(bootPolicyV2);
        info = bootPolicyInfo(header.Version, bootPolicyV2.BpmRevision, bootPolicyV2.BpSvn, bootPolicyV2.AcmSvn,
                              bootPolicyV2.NemDataSize);
    }
    else {
        headerSize = sizeof(bootPolicyV1);
        info = bootPolicyInfo(header.Version, bootPolicyV1.BpmRevision, bootPolicyV1.BpSvn, bootPolicyV1.AcmSvn,
                              bootPolicyV1.NemDataSize);
    }
    const ItemFixedState fixed = fixedStateInRawArea(model, parent);
    const UModelIndex index = model->addItem(
        localOffset, Types::BootGuardManifest, keyManifest ? Subtypes::KeyManifest : Subtypes::BootPolicy,
        UString(keyManifest ? "Boot Guard key manifest" : "Boot Guard boot policy"), UString(), info,
        manifest.left(headerSize), manifest.mid(headerSize), UByteArray(), fixed, parent);
    if (keyManifest)
        return U_SUCCESS;

    std::vector<BootPolicyElement> elements;
    if (!(version2 ? bootPolicyV2Elements(reader, header.KeySignatureOffset, elements)
                   : bootPolicyV1Elements(reader, 0, elements)))
        return U_SUCCESS;
    for (size_t i = 0; i < elements.size(); i++) {
        const UINT32 offset = elements[i].offset;
        const UINT32 end = i + 1 < elements.size() ? elements[i + 1].offset : (UINT32)manifest.size();
        const UByteArray data = manifest.mid(offset, end - offset);
        model->addItem(offset, Types::BootPolicyElement, 0, bootPolicyElementName(elements[i].signature),
                       UString(), bootPolicyElementInfo(data, elements[i].signature, version2), UByteArray(), data,
                       UByteArray(), fixed, index);
    }
    return U_SUCCESS;
}

USTATUS FfsParser::findNextRawAreaItem(const UModelIndex & index, const UByteArray & data,
                                       const UINT32 localOffset, UINT8 & nextItemType, UINT32 & nextItemOffset,
                                       UINT32 & nextItemSize, UINT32 & nextItemAlternativeSize,
                                       const bool placeOnly, UINT32* coveredEnd)
{
    UINT32 dataSize = (UINT32)data.size();

    if (dataSize < sizeof(UINT32))
        return U_STORES_NOT_FOUND;

    const ByteReader reader(data);
    CONTROLLER_FIRMWARE_PLACE firmware = { };
    UINT32 ownCoveredEnd = 0;
    if (!coveredEnd)
        coveredEnd = &ownCoveredEnd;
    UINT32 offset = localOffset;
    for (; offset < dataSize - sizeof(UINT32); offset++) {
        UINT32 signature = 0;
        (void)reader.read(offset, signature);
        UINT32 restSize = dataSize - offset;
        if (isFujitsuPieceCount(signature) && fujitsuPackedSize(reader, offset) != 0) {
            // Other formats start with such small numbers too, so this goes in front of them
            nextItemType = Types::VendorData;
            nextItemSize = fujitsuPackedSize(reader, offset);
            nextItemAlternativeSize = nextItemSize;
            nextItemOffset = offset;
            break;
        }
        else if (signature == INTEL_MICROCODE_HEADER_VERSION_1) { // Intel microcode
            // Check microcode header candidate
            INTEL_MICROCODE_HEADER ucodeHeader;
            if (!reader.read(offset, ucodeHeader) || FALSE == intelMicrocodeHeaderValid(&ucodeHeader)) {
                continue;
            }

            // Check size candidate
            if (ucodeHeader.TotalSize == 0)
                continue;

            // All checks passed, microcode found
            nextItemType = Types::IntelMicrocode;
            nextItemSize = ucodeHeader.TotalSize;
            nextItemAlternativeSize = ucodeHeader.TotalSize;
            nextItemOffset = offset;
            break;
        }
        else if (signature == EFI_FV_SIGNATURE) {
            // The signature is inside the header, so the volume must not start before the search start
            if (offset < localOffset + EFI_FV_SIGNATURE_OFFSET)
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
            nextItemAlternativeSize = 0;
            UINT64 entryOffset = (UINT64)volumeOffset + sizeof(EFI_FIRMWARE_VOLUME_HEADER);
            EFI_FV_BLOCK_MAP_ENTRY entry;
            bool blockMapEnds = false;
            while (reader.read(entryOffset, entry)) {
                if (entry.NumBlocks == 0 || entry.Length == 0) {
                    blockMapEnds = true;
                    break;
                }
                nextItemAlternativeSize += entry.NumBlocks * entry.Length;
                entryOffset += sizeof(EFI_FV_BLOCK_MAP_ENTRY);
            }
            if (!blockMapEnds) {
                continue;
            }

            // All checks passed, volume found
            nextItemType = Types::Volume;
            nextItemSize = (UINT32)volumeHeader.FvLength;
            nextItemOffset = volumeOffset;
            break;
        }
        else if (signature == BPDT_GREEN_SIGNATURE || signature == BPDT_YELLOW_SIGNATURE) {
            BPDT_HEADER bpdtHeader;
            if (!reader.read(offset, bpdtHeader))
                continue;

            // Check NumEntries to be sane
            if (bpdtHeader.NumEntries > 0x100)
                continue;

            // Check HeaderVersion to be 1
            if (bpdtHeader.HeaderVersion != BPDT_HEADER_VERSION_1) // Check only for IFWI 2.0 headers in raw areas
                continue;

            // Check RedundancyFlag to be 0 or 1, only for IFWI 2.0 headers in raw areas
            if (bpdtHeader.RedundancyFlag != 0 && bpdtHeader.RedundancyFlag != 1)
                continue;

            // Check data size again
            std::vector<BPDT_ENTRY> ptEntries;
            if (!reader.readArray(offset + sizeof(BPDT_HEADER), bpdtHeader.NumEntries, ptEntries))
                continue;

            UINT32 sizeCandidate = 0;
            // Parse partition table
            for (UINT16 i = 0; i < bpdtHeader.NumEntries; i++) {
                const BPDT_ENTRY & ptEntry = ptEntries[i];
                // Check that entry is present in the image
                if (ptEntry.Offset != 0
                    && ptEntry.Offset != 0xFFFFFFFF
                    && ptEntry.Size != 0
                    && sizeCandidate < ptEntry.Offset + ptEntry.Size) {
                    sizeCandidate = ptEntry.Offset + ptEntry.Size;
                }
            }

            // Check size candidate
            if (sizeCandidate == 0 || sizeCandidate > restSize) {
                if (!placeOnly)
                    msgError(BpdtMessages::StoreSizeInvalid,
                             usprintf("Invalid BpdtStore size (sizeCandidate = %Xh, restSize = %Xh)",
                                      sizeCandidate, restSize),
                             index);
                continue;
            }

            // All checks passed, BPDT found
            nextItemType = Types::BpdtStore;
            nextItemSize = sizeCandidate;
            nextItemAlternativeSize = sizeCandidate;
            nextItemOffset = offset;
            break;
        }
        else if (signature == NSDB_STORE_SIGNATURE) {
            if (!isNsdbStore(data, offset))
                continue;

            NSDB_STORE_HEADER nsdbHeader;
            (void)reader.read(offset, nsdbHeader);
            nextItemType = Types::DirectoryTable;
            nextItemSize = nsdbHeader.Length;
            nextItemAlternativeSize = nsdbHeader.Length;
            nextItemOffset = offset;
            break;
        }
        else if (signature == (UINT32)INTEL_FIT_SIGNATURE) {
            const UINT32 fitSize = fitTableSize(data, offset);
            if (fitSize == 0)
                continue;

            nextItemType = Types::DirectoryTable;
            nextItemSize = fitSize;
            nextItemAlternativeSize = fitSize;
            nextItemOffset = offset;
            break;
        }
        else if (signature == (UINT32)INTEL_KEY_MANIFEST_SIGNATURE
                 || signature == (UINT32)INTEL_BOOT_POLICY_SIGNATURE
                 || signature == (UINT32)INTEL_FSP_MANIFEST_SIGNATURE) {
            const UINT32 manifestSize = bootGuardManifestSize(data, offset);
            if (manifestSize == 0 || isBodyOfStrayFile(data, offset, manifestSize))
                continue;

            nextItemType = Types::BootGuardManifest;
            nextItemSize = manifestSize;
            nextItemAlternativeSize = manifestSize;
            nextItemOffset = offset;
            break;
        }
        else if ((signature & 0xFFFF) == INTEL_ACM_MODULE_TYPE
                 && (signature >> 16) <= INTEL_ACM_SUBTYPE_BOOT_GUARD) {
            const UINT32 acmSize = intelAcmSize(data, offset);
            if (acmSize == 0)
                continue;

            nextItemType = Types::IntelAcm;
            nextItemSize = acmSize;
            nextItemAlternativeSize = acmSize;
            nextItemOffset = offset;
            break;
        }
        else if (isControllerFirmwareValue(signature)
                 && findControllerFirmware(data, localOffset, offset, signature, firmware)) {
            // Firmware that doesn't state its size ends at the next item. That can be more of such firmware, of
            // which only the place counts, so this goes no deeper
            if (firmware.size == 0) {
                UINT32 end = dataSize;
                UINT32 searchOffset = offset + CONTROLLER_FIRMWARE_MIN_SIZE;
                for (UINT32 i = 0; !placeOnly && i <= CONTROLLER_FIRMWARE_MAX_INNER_BLOCKS; i++) {
                    end = dataSize;
                    if (findNextRawAreaItem(index, data, searchOffset, nextItemType, nextItemOffset, nextItemSize,
                                            nextItemAlternativeSize, true)
                        != U_SUCCESS)
                        break;
                    end = nextItemOffset;
                    if (nextItemType != Types::ControllerFirmware
                        || (nextItemOffset - firmware.offset) % CONTROLLER_FIRMWARE_ALIGNMENT == 0)
                        break;
                    searchOffset = nextItemOffset + nextItemSize;
                }
                firmware.size = controllerFirmwareOpenSize(data, firmware.offset, end);
            }

            nextItemType = Types::ControllerFirmware;
            nextItemSize = firmware.size;
            nextItemAlternativeSize = firmware.size;
            nextItemOffset = firmware.offset;
            break;
        }
        else if (offset >= *coveredEnd && isHpCopyTableValue(signature)) {
            UINT32 coveredSize = 0;
            const UINT32 tableSize = hpCopyTableSize(data, offset, coveredSize);
            if (tableSize == 0) {
                *coveredEnd = offset + coveredSize;
                continue;
            }

            nextItemType = Types::VendorData;
            nextItemSize = tableSize;
            nextItemAlternativeSize = tableSize;
            nextItemOffset = offset;
            break;
        }
        else if (isVendorDataValue(signature)) {
            UINT32 blockOffset = 0;
            const UINT32 blockSize = findVendorData(data, localOffset, offset, blockOffset);
            if (blockSize == 0)
                continue;

            nextItemType = Types::VendorData;
            nextItemSize = blockSize;
            nextItemAlternativeSize = blockSize;
            nextItemOffset = blockOffset;
            break;
        }
        else if (offset >= *coveredEnd && isEmbeddedDataValue(signature)) {
            UINT32 coveredSize = 0;
            EMBEDDED_DATA_INFO item;
            const UINT32 blockSize = embeddedDataSize(data, offset, coveredSize, item);
            if (blockSize == 0) {
                *coveredEnd = offset + coveredSize;
                continue;
            }

            nextItemType = item.type;
            nextItemSize = blockSize;
            nextItemAlternativeSize = blockSize;
            nextItemOffset = offset;
            break;
        }
        else if (const RawAreaFormat* format = rawAreaFormatByValue(signature)) {
            const UINT32 formatSize = format->size(reader, offset);
            if (formatSize == 0)
                continue;

            nextItemType = format->itemType;
            nextItemSize = formatSize;
            nextItemAlternativeSize = formatSize;
            nextItemOffset = offset;
            break;
        }
        else if (signature == RECOVERY_STARTUP_AP_DATA_X86_SIGNATURE) {
            // A volume can start with the same bytes, its header keeps the first 16 for them
            UINT32 volumeSignature = 0;
            if (data.mid(offset, RECOVERY_STARTUP_AP_DATA_X86_SIZE) != RECOVERY_STARTUP_AP_DATA_X86_128K
                || (reader.read((UINT64)offset + EFI_FV_SIGNATURE_OFFSET, volumeSignature)
                    && volumeSignature == EFI_FV_SIGNATURE)) {
                continue;
            }

            nextItemType = Types::StartupApDataEntry;
            nextItemSize = RECOVERY_STARTUP_AP_DATA_X86_SIZE;
            nextItemAlternativeSize = RECOVERY_STARTUP_AP_DATA_X86_SIZE;
            nextItemOffset = offset;
            break;
        }
        else if (signature == 0 && hpRangeTableSize(data, offset) != 0) {
            nextItemType = Types::DirectoryTable;
            nextItemSize = hpRangeTableSize(data, offset);
            nextItemAlternativeSize = nextItemSize;
            nextItemOffset = offset;
            break;
        }
        else if (signature == LENV_STORE_SIGNATURE) {
            // A copy of a LENV store fills a 4 KB block, and the signature anywhere else is text in code or data
            if (offset % LENV_STORE_COPY_SIZE != 0 || restSize < LENV_STORE_COPY_SIZE)
                continue;

            // The tables found in raw areas are told apart by their signatures
            nextItemType = Types::DirectoryTable;
            nextItemSize = LENV_STORE_COPY_SIZE;
            nextItemAlternativeSize = LENV_STORE_COPY_SIZE;
            nextItemOffset = offset;
            break;
        }
        else if (signature == INSYDE_FLASH_DEVICE_MAP_SIGNATURE) {
            INSYDE_FLASH_DEVICE_MAP_HEADER fdmHeader;
            if (!reader.read(offset, fdmHeader))
                continue;

            // A store can't be smaller than its header, a zero size would also find the same store again forever
            if (fdmHeader.Size < sizeof(INSYDE_FLASH_DEVICE_MAP_HEADER) || restSize < fdmHeader.Size)
                continue;

            if (fdmHeader.Revision > 4) {
                if (!placeOnly)
                    msgWarning(
                        FdmMessages::RevisionUnknown,
                        usprintf("Insyde Flash Device Map candidate with unknown revision %u", fdmHeader.Revision),
                        index);
                continue;
            }

            // All checks passed, FDM found
            nextItemType = Types::InsydeFlashDeviceMapStore;
            nextItemSize = fdmHeader.Size;
            nextItemAlternativeSize = fdmHeader.Size;
            nextItemOffset = offset;
            break;
        }
        else if (nvramMeFitParsing && signature == DVAR_STORE_SIGNATURE) {
            DVAR_STORE_HEADER dvarHeader;
            if (!reader.read(offset, dvarHeader))
                continue;
            UINT32 storeSize = 0xFFFFFFFF - dvarHeader.StoreSizeC;
            // A store can't be smaller than its header, a zero size would also find the same store again forever
            if (storeSize < sizeof(DVAR_STORE_HEADER) || restSize < storeSize)
                continue;

            // All checks passed, DVAR store found
            nextItemType = Types::DellDvarStore;
            nextItemSize = storeSize;
            nextItemAlternativeSize = storeSize;
            nextItemOffset = offset;
            break;
        }
        else if (nvramMeFitParsing
                 && (signature == NVRAM_VSS_STORE_SIGNATURE
                     || signature == NVRAM_APPLE_SVS_STORE_SIGNATURE
                     || signature == NVRAM_APPLE_NSS_STORE_SIGNATURE)) {
            // Insyde images keep VSS stores outside NVRAM volumes too. A formatted store must hold its header and
            // a variable that starts right after it, as a signature alone also turns up in code and data
            VSS_VARIABLE_STORE_HEADER vssHeader;
            UINT16 startId = 0;
            if (!reader.read(offset, vssHeader)
                || vssHeader.Format != NVRAM_VSS_VARIABLE_STORE_FORMATTED
                || vssHeader.Size <= sizeof(VSS_VARIABLE_STORE_HEADER)
                || restSize < vssHeader.Size
                || !reader.read(offset + sizeof(VSS_VARIABLE_STORE_HEADER), startId)
                || startId != NVRAM_VSS_VARIABLE_START_ID) {
                continue;
            }

            // All checks passed, VSS store found
            nextItemType = Types::VssStore;
            nextItemSize = vssHeader.Size;
            nextItemAlternativeSize = vssHeader.Size;
            nextItemOffset = offset;
            break;
        }
        else if (nvramMeFitParsing && signature == INSYDE_FDC_STORE_SIGNATURE) {
            // The store holds the header of the NVRAM volume its defaults belong to, and isn't that volume
            INSYDE_FDC_STORE_HEADER fdcHeader;
            if (!reader.read(offset, fdcHeader)
                || fdcHeader.VolumeHeader.Signature != EFI_FV_SIGNATURE
                || fdcHeader.Size <= sizeof(fdcHeader)
                || restSize < fdcHeader.Size) {
                continue;
            }

            nextItemType = Types::FdcStore;
            nextItemSize = fdcHeader.Size;
            nextItemAlternativeSize = fdcHeader.Size;
            nextItemOffset = offset;
            break;
        }
        else if (nvramMeFitParsing
                 && (signature == NVRAM_VSS2_AUTH_STORE_VALUE || signature == NVRAM_FDC_STORE_VALUE)) {
            // Stores with default settings lie outside NVRAM volumes, often several behind each other
            VSS2_VARIABLE_STORE_HEADER storeHeader;
            UINT16 startId = 0;
            const UByteArray guid = data.mid(offset, sizeof(EFI_GUID));
            if ((guid != NVRAM_VSS2_AUTH_VAR_KEY_DATABASE_GUID && guid != NVRAM_FDC_STORE_GUID)
                || !reader.read(offset, storeHeader)
                || storeHeader.Format != NVRAM_VSS_VARIABLE_STORE_FORMATTED
                || storeHeader.Size <= sizeof(storeHeader)
                || restSize < storeHeader.Size
                || !reader.read(offset + sizeof(storeHeader), startId)
                || startId != NVRAM_VSS_VARIABLE_START_ID) {
                continue;
            }

            nextItemType = Types::Vss2Store;
            nextItemSize = storeHeader.Size;
            nextItemAlternativeSize = storeHeader.Size;
            nextItemOffset = offset;
            break;
        }

        // Since the AMD microcode header lacks a clear signature, we attempt to parse it as a last resort. Its
        // loader ID, which amdMicrocodeHeaderValid() checks too, rules out most offsets before anything else
        else {
            UINT16 loaderId = 0;
            AMD_MICROCODE_HEADER ucodeHeader;
            if (!reader.read(offset + offsetof(AMD_MICROCODE_HEADER, LoaderID), loaderId)
                || (loaderId >> 8) != 0x80
                || !reader.read(offset, ucodeHeader)
                || FALSE == amdMicrocodeHeaderValid(&ucodeHeader)) {
                continue;
            }

            UINT32 microcodeLen = amdMicrocodeGetSize(&ucodeHeader);
            // A microcode can't be smaller than its own header, parseAmdMicrocodeHeader() would reject it anyway
            if (microcodeLen < sizeof(AMD_MICROCODE_HEADER) || restSize < microcodeLen) {
                continue;
            }

            nextItemType = Types::AmdMicrocode;
            nextItemSize = microcodeLen;
            nextItemAlternativeSize = microcodeLen;
            nextItemOffset = offset;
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

    // Blocks vendors put at the end of a volume are known data, and so is HP's signature in front of one
    UINT8 type = 0;
    UINT32 offset = 0;
    UINT32 size = 0;
    UINT32 alternativeSize = 0;
    if (findNextRawAreaItem(index, data, 0, type, offset, size, alternativeSize, true) == U_SUCCESS
        && type == Types::VendorData
        && (offset == 0 || offset == HP_VERSION_SIGNATURE_SIZE))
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

// A Phoenix protected ranges hash file can state the size of its table as its own, leaving out its header, so the
// end of the table lies after the file. Returns how many bytes the size is short by. A right size is never taken
// for a short one: no number of entries makes the two layouts' tables differ by a file header
static UINT32 phoenixHashFileShortBy(const UByteArray & volumeBody, const UINT32 fileOffset, const UINT32 fileSize)
{
    const ByteReader reader(volumeBody);
    EFI_FFS_FILE_HEADER fileHeader;
    PROTECTED_RANGE_VENDOR_HASH_FILE_HEADER_PHOENIX table;
    if (!reader.read(fileOffset, fileHeader)
        || !reader.read((UINT64)fileOffset + sizeof(fileHeader), table)
        || table.Signature != BG_VENDOR_HASH_FILE_SIGNATURE_PHOENIX
        || table.NumEntries == 0
        || volumeBody.mid(fileOffset, sizeof(EFI_GUID)) != PROTECTED_RANGE_VENDOR_HASH_FILE_GUID_PHOENIX)
        return 0;
    const UINT64 count = table.NumEntries;
    if (fileSize != sizeof(table) + count * sizeof(PROTECTED_RANGE_VENDOR_HASH_FILE_ENTRY)
        && fileSize != sizeof(table) + count * sizeof(PROTECTED_RANGE_VENDOR_HASH_FILE_ENTRY_SHA384))
        return 0;
    return reader.fits(fileOffset, (UINT64)fileSize + sizeof(fileHeader)) ? (UINT32)sizeof(fileHeader) : 0;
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

    // Parse Microcode volume with a dedicated function
    if (model->subtype(index) == Subtypes::AppleMicrocodeVolume) {
        return parseMicrocodeVolumeBody(index);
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
            // Dell has a volume with a table in place of files
            if (vendorDataSize(volumeBody, fileOffset) == 0)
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
                    model->addInfo(fileIndex, UString("\nAlignment bytes: ") + info);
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

        // Parse NVAR store. A file of its GUID holding something else, such as a DVAR store after erased bytes,
        // is parsed as other raw files
        if (fileGuid == NVRAM_NVAR_STORE_FILE_GUID && nvarStoreOrErased(model->body(index))) {
            model->setText(index, UString("NVAR store"));
            return nvramParser->parseNvarStore(index);
        }
        else if (fileGuid == NVRAM_NVAR_PEI_EXTERNAL_DEFAULTS_FILE_GUID) {
            model->setText(index, UString("NVRAM external defaults"));
            return nvramParser->parseNvarStore(index);
        }
        else if (fileGuid == NVRAM_NVAR_BB_DEFAULTS_FILE_GUID) {
            model->setText(index, UString("NVAR BB defaults"));
            return nvramParser->parseNvarStore(index);
        }
        // Parse vendor hash file
        else if (fileGuid == PROTECTED_RANGE_VENDOR_HASH_FILE_GUID_PHOENIX) {
            return parseVendorHashFile(fileGuid, index);
        }
        // Parse AMI ROM hole
        else if (fileGuid == AMI_ROM_HOLE_FILE_GUID_0
                 || fileGuid == AMI_ROM_HOLE_FILE_GUID_1
                 || fileGuid == AMI_ROM_HOLE_FILE_GUID_2
                 || fileGuid == AMI_ROM_HOLE_FILE_GUID_3
                 || fileGuid == AMI_ROM_HOLE_FILE_GUID_4
                 || fileGuid == AMI_ROM_HOLE_FILE_GUID_5
                 || fileGuid == AMI_ROM_HOLE_FILE_GUID_6
                 || fileGuid == AMI_ROM_HOLE_FILE_GUID_7
                 || fileGuid == AMI_ROM_HOLE_FILE_GUID_8
                 || fileGuid == AMI_ROM_HOLE_FILE_GUID_9
                 || fileGuid == AMI_ROM_HOLE_FILE_GUID_10
                 || fileGuid == AMI_ROM_HOLE_FILE_GUID_11
                 || fileGuid == AMI_ROM_HOLE_FILE_GUID_12
                 || fileGuid == AMI_ROM_HOLE_FILE_GUID_13
                 || fileGuid == AMI_ROM_HOLE_FILE_GUID_14
                 || fileGuid == AMI_ROM_HOLE_FILE_GUID_15) {
            model->setText(index, UString("AMI ROM hole"));
            // Mark ROM hole file as Fixed in the image
            model->setFixed(index, Fixed);
            addPin(index, PinReasons::RomHole);
            // The data the hole is kept for can be a volume or other known items
            return parseRawArea(index);
        }
        // Parse HP ROM layout table, a file of its GUID without the table's signature is parsed as other raw files
        else if (fileGuid == HP_ROM_LAYOUT_FILE_GUID && parseHpRomLayout(index) == U_SUCCESS) {
            return U_SUCCESS;
        }

        // Brute-force mode tries the body as an image once the normal parse is done, which it keeps
        if (bruteForce)
            bruteForceImageBodies.push_back(index);
        if (parseSections(model->body(index), index, true) != U_SUCCESS) {
            if (!nvramMeFitParsing)
                return U_SUCCESS;
            // Without sections, a raw file holds the same data a raw section can: vendors put PE images,
            // NVAR stores and ACPI tables into raw files without a section around them
            if (nvramParser->parseNvarStore(index, true) == U_SUCCESS) {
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
    if (padding.left(RECOVERY_STARTUP_AP_DATA_X86_SIZE) == RECOVERY_STARTUP_AP_DATA_X86_128K) {
        // Rename the file
        model->setName(index, UString("Startup AP data padding file"));

        // The data is found as an item of the raw area, as are the FIT and the components it lists behind it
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
                    model->addInfo(sectionIndex, UString("\nAlignment bytes: ") + info);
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
            return parsePhoenixCodeReferenceHeader(section, localOffset, parent, index, probe);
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
        EFI_TIANO_HEADER streamHeader;
        if (!reader.read(commonHeaderSize, streamHeader))
            return U_INVALID_SECTION;
        compressedSectionHeader.CompressionType = EFI_STANDARD_COMPRESSION;
        compressedSectionHeader.UncompressedLength = streamHeader.OrigSize;
        headerSize = commonHeaderSize;
        sectionEnd = std::min(sectionEnd, (UINT64)headerSize + sizeof(streamHeader) + streamHeader.CompSize);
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
        if (reader.read(headerSize, certificate))
            leakedKey = leakedKeyLookup(rsa2048PublicKeyPem(certificate.PublicKey));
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
                additionalInfo += UString("\nCertificate subtype: unknown, GUID ")
                    + guidToUString(winCertificateUefiGuid.CertType);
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
        additionalInfo += UString("\nSigning key is leaked: ") + leakedKey;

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
        case EFI_SECTION_FREEFORM_SUBTYPE_GUID: return parseRawArea(index);
        case EFI_SECTION_VERSION:               return parseVersionSectionBody(index);
        case EFI_SECTION_DXE_DEPEX:
        case EFI_SECTION_PEI_DEPEX:
        case EFI_SECTION_MM_DEPEX:              return parseDepexSectionBody(index);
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

    // Decompress section
    UINT8 algorithm = COMPRESSION_ALGORITHM_NONE;
    UINT32 dictionarySize = 0;
    UByteArray decompressed;
    UByteArray efiDecompressed;
    USTATUS result =
        decompress(model->body(index), compressionType, algorithm, dictionarySize, decompressed, efiDecompressed);
    if (result) {
        msgError(SectionMessages::CompressedUnpackFailed,
                 UString("Decompression failed with error ") + errorCodeToUString(result), index);
        return U_SUCCESS;
    }

    // Check reported uncompressed size
    if (uncompressedSize != (UINT32)decompressed.size()) {
        msgError(SectionMessages::CompressedSizeDiffers,
                 usprintf("Decompressed size stored in header %Xh (%u) differs from actual %Xh (%u)",
                          uncompressedSize, uncompressedSize, (UINT32)decompressed.size(),
                          (UINT32)decompressed.size()),
                 index);
        model->addInfo(index,
                       usprintf("\nActual decompressed size: %Xh (%u)", (UINT32)decompressed.size(),
                                (UINT32)decompressed.size()));
    }

    // Check for undecided compression algorithm, this is a special case
    if (algorithm == COMPRESSION_ALGORITHM_UNDECIDED) {
        // Try preparse of sections decompressed with Tiano algorithm
        if (U_SUCCESS == parseSections(decompressed, index, true)) {
            algorithm = COMPRESSION_ALGORITHM_TIANO;
        }
        // Try preparse of sections decompressed with EFI 1.1 algorithm
        else if (U_SUCCESS == parseSections(efiDecompressed, index, true)) {
            algorithm = COMPRESSION_ALGORITHM_EFI11;
            decompressed = efiDecompressed;
        }
        else {
            msgError(SectionMessages::CompressedAlgorithmUnclear,
                     UString("Can't guess the correct decompression algorithm, both preparse steps are failed"),
                     index);
        }
    }

    // Add info
    model->addInfo(index, UString("\nCompression algorithm: ") + compressionTypeToUString(algorithm));
    if (algorithm == COMPRESSION_ALGORITHM_LZMA || algorithm == COMPRESSION_ALGORITHM_LZMA_INTEL_LEGACY) {
        model->addInfo(index, usprintf("\nLZMA dictionary size: %Xh", dictionarySize));
    }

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
    UByteArray efiDecompressed;
    UString info;
    bool parseCurrentSection = true;
    UINT8 algorithm = COMPRESSION_ALGORITHM_NONE;
    UINT32 dictionarySize = 0;
    UByteArray baGuid = UByteArray(reinterpret_cast<const char*>(&guid), sizeof(EFI_GUID));
    // Tiano compressed section
    if (baGuid == EFI_GUIDED_SECTION_TIANO) {
        USTATUS result = decompress(model->body(index), EFI_STANDARD_COMPRESSION, algorithm, dictionarySize,
                                    processed, efiDecompressed);
        if (result) {
            msgError(SectionMessages::TianoUnpackFailed,
                     UString("Decompression failed with error ") + errorCodeToUString(result), index);
            return U_SUCCESS;
        }

        // Check for undecided compression algorithm, this is a special case
        if (algorithm == COMPRESSION_ALGORITHM_UNDECIDED) {
            // Try preparse of sections decompressed with Tiano algorithm
            if (U_SUCCESS == parseSections(processed, index, true)) {
                algorithm = COMPRESSION_ALGORITHM_TIANO;
            }
            // Try preparse of sections decompressed with EFI 1.1 algorithm
            else if (U_SUCCESS == parseSections(efiDecompressed, index, true)) {
                algorithm = COMPRESSION_ALGORITHM_EFI11;
                processed = efiDecompressed;
            }
            else {
                msgError(
                    SectionMessages::TianoAlgorithmUnclear,
                    UString("Can't guess the correct decompression algorithm, both preparse steps are failed"),
                    index);
                parseCurrentSection = false;
            }
        }

        info = UString("\nCompression algorithm: ")
            + compressionTypeToUString(algorithm)
            + usprintf("\nDecompressed size: %Xh (%u)", (UINT32)processed.size(), (UINT32)processed.size());
    }
    // LZMA compressed section
    else if (baGuid == EFI_GUIDED_SECTION_LZMA
             || baGuid == EFI_GUIDED_SECTION_LZMA_HP
             || baGuid == EFI_GUIDED_SECTION_LZMA_MS) {
        USTATUS result = decompress(model->body(index), EFI_CUSTOMIZED_COMPRESSION, algorithm, dictionarySize,
                                    processed, efiDecompressed);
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
                                    dictionarySize, processed, efiDecompressed);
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
    if (parentFileGuid == AMI_FW_KEY_FILE_GUID) {
        const UByteArray key = model->body(index);
        const UString leakedKey = key.size() == 256
            ? leakedKeyLookup(rsa2048PublicKeyPem(reinterpret_cast<const UINT8*>(key.constData())))
            : UString();
        if (!leakedKey.isEmpty()) {
            model->addInfo(index, UString("\nKey is leaked: ") + leakedKey);
            msgWarning(AmiMessages::FirmwareKeyLeaked,
                       UString("AMI firmware key is leaked (")
                           + leakedKey
                           + UString("), anyone can sign capsules this firmware accepts"),
                       index);
        }
    }

    // Apple stores firmware info in AppleRomInformation.
    if (parentFileGuid == EFI_APPLE_ROM_INFO_FILE_GUID) {
        const UByteArray body = model->body (index);
        const UString text = UString ("\nApple ROM information:\n") + uFromLatin1 (body.constData(), (size_t)body.size());
        model->addInfo (index, text);
        model->addInfo (parentFile, text);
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
    else if (parentFileGuid == NVRAM_NVAR_EXTERNAL_DEFAULTS_FILE_GUID) { // AMI NVRAM external defaults
        // Rename parent file
        model->setText(parentFile, UString("NVRAM external defaults"));
        // Parse NVAR area
        return nvramParser->parseNvarStore(index);
    }
    else if (parentFileGuid == FFS_PHOENIX_RAW_SECTION_EVSA_GUID) { // Phoenix NVRAM external defaults
        // Rename parent file
        model->setText(parentFile, UString("Phoenix NVRAM EVSA"));
        // Parse NVAR area
        return nvramParser->parseNvramVolumeBody(index);
    }
    else if (parentFileGuid == PROTECTED_RANGE_VENDOR_HASH_FILE_GUID_AMI
             || parentFileGuid == PROTECTED_RANGE_VENDOR_HASH_FILE_GUID_AMI_VOLUMES
             || parentFileGuid == PROTECTED_RANGE_VENDOR_HASH_FILE_GUID_AMI_VOLUMES2) { // AMI vendor hash file
        // Parse AMI vendor hash file
        return parseVendorHashFile(parentFileGuid, index);
    }

    // Brute-force mode tries the body as an image once the normal parse is done, which it keeps
    if (bruteForce)
        bruteForceImageBodies.push_back(index);
    if (!nvramMeFitParsing)
        return U_SUCCESS;
    if (nvramParser->parseNvarStore(index, true) == U_SUCCESS) {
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
        info += usprintf("\nDOS signature: %04Xh, a legacy option ROM's\nOption ROM size: %02Xh (%Xh bytes)",
                         dosHeader.e_magic, blocks, blocks * 512u);
        if (blocks * 512u > (UINT32)body.size())
            info += UString(", more than the section holds");
        const UString deviceInfo = optionRomDeviceInfo(reader, 0);
        if (!deviceInfo.isEmpty())
            info += UString("\n") + deviceInfo;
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
        UINT32 coveredSize = 0;
        EMBEDDED_DATA_INFO picture;
        if (isMsiData(body, text, info)) {
            model->setText(index, text);
            model->addInfo(index, UString("\n") + info);
            return U_SUCCESS;
        }
        if (embeddedDataSize(body, 0, coveredSize, picture) == (UINT32)body.size()) {
            model->setText(index, picture.name);
            model->addInfo(index, UString("\n") + picture.info.left(picture.info.length() - 1));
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

    if (scrambled)
        info += UString(
            "\nScrambled: Yes, bytes are inverted and their nibbles swapped, except 33h, 55h, AAh and CCh");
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
    if (magic == EFI_IMAGE_PE_OPTIONAL_HDR32_MAGIC) {
        imageBase = optionalHeader32.ImageBase;
        if (optionalHeader32.NumberOfRvaAndSizes > EFI_IMAGE_DIRECTORY_ENTRY_BASERELOC)
            relocationDirectory = optionalHeader32.DataDirectory[EFI_IMAGE_DIRECTORY_ENTRY_BASERELOC];
        info += usprintf("\nOptional header signature: %04Xh\nSubsystem: %04Xh\nAddress of entry point: %Xh\n"
                         "Base of code: %Xh\nImage base: %Xh",
                         optionalHeader32.Magic, optionalHeader32.Subsystem, optionalHeader32.AddressOfEntryPoint,
                         optionalHeader32.BaseOfCode, optionalHeader32.ImageBase);
    }
    else if (magic == EFI_IMAGE_PE_OPTIONAL_HDR64_MAGIC) {
        imageBase = optionalHeader64.ImageBase;
        if (optionalHeader64.NumberOfRvaAndSizes > EFI_IMAGE_DIRECTORY_ENTRY_BASERELOC)
            relocationDirectory = optionalHeader64.DataDirectory[EFI_IMAGE_DIRECTORY_ENTRY_BASERELOC];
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

    // Search for AMD Microcode in certain PE images
    searchForAmdMicrocode(index);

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

    // Search for AMD Microcode in certain TE images
    searchForAmdMicrocode(index);

    splitExecutableAtBiosInfo(index);

    return U_SUCCESS;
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


// Image parsers run inside files and sections only in brute-force mode, so an item below an image below one of
// them lies in an image that mode found
static bool inImageInFile(const TreeModel* model, const UModelIndex & index)
{
    bool imageSeen = false;
    for (UModelIndex above = model->parent(index); above.isValid(); above = model->parent(above)) {
        const UINT8 type = model->type(above);
        if (type == Types::Image)
            imageSeen = true;
        else if (imageSeen && (type == Types::File || type == Types::Section))
            return true;
    }
    return false;
}

// The last VTF below an item, outside of compressed data
static UModelIndex lastVtfBelow(const TreeModel* model, const UModelIndex & index)
{
    UModelIndex last;
    for (int row = 0; row < model->rowCount(index); row++) {
        const UModelIndex child = model->index(row, 0, index);
        if (model->compressed(child))
            continue;
        const bool isVtf = model->type(child) == Types::File
            && model->header(child).left(sizeof(EFI_GUID)) == EFI_FFS_VOLUME_TOP_FILE_GUID;
        const UModelIndex vtf = isVtf ? child : lastVtfBelow(model, child);
        if (vtf.isValid()
            && (!last.isValid()
                || (UINT64)model->base(vtf) + model->fullSize(vtf)
                    > (UINT64)model->base(last) + model->fullSize(last)))
            last = vtf;
    }
    return last;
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
        checkHpRangeTables(index);
        verifyFormats(*this, index, true);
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
            amdBios = isAmdContainer(parent);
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

    // Find and parse FIT
    splitExecutableAtFit();
    fitParser->parseFit(index);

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

void FfsParser::addRecoveryPath(const UModelIndex & index, const UINT8 reason)
{
    // An image brute-force mode found in a file is not the platform's layout, so nothing in it is on the path
    if (!index.isValid() || inImageInFile(model, index))
        return;
    const std::vector<ItemRecord> recoveryPaths = model->records(index, RecordKinds::RecoveryPath);
    for (size_t i = 0; i < recoveryPaths.size(); i++) {
        RECOVERY_PATH_RECORD recoveryPathRecord = { };
        if (ByteReader(recoveryPaths[i].data).read(0, recoveryPathRecord) && recoveryPathRecord.reason == reason)
            return;
    }
    RECOVERY_PATH_RECORD recoveryPathRecord = { };
    recoveryPathRecord.reason = reason;
    (void)addRecord(index, recoveryPathRecord);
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

bool FfsParser::addReference(const UModelIndex & source, const UINT32 field, const UINT8 width, const UINT64 value,
                             const UINT8 encoding, const UINT8 purpose)
{
    REFERENCE_RECORD referenceRecord = { };
    referenceRecord.value = value;
    referenceRecord.field = field;
    referenceRecord.width = width;
    referenceRecord.encoding = encoding;
    referenceRecord.purpose = purpose;
    ReferenceTarget target;
    referenceRecord.notFound = !resolveReference(model, source, referenceRecord, target);
    return addRecord(source, referenceRecord);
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

// Top swap exchanges the two topmost blocks below 4 GB, of 64 KB to 8 MB, by inverting one address bit. An image
// in one of them that is linked for the other runs in place once they are swapped
static bool topSwapped(const UINT64 address, const UINT64 imageBase)
{
    const UINT64 limit = 0x100000000ULL;
    const UINT64 blockSize = address ^ imageBase;
    return address < limit
        && imageBase < limit
        && blockSize >= 0x10000
        && blockSize <= 0x800000
        && (blockSize & (blockSize - 1)) == 0
        && address >= limit - 2 * blockSize
        && imageBase >= limit - 2 * blockSize;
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
                model->addInfoLine(image, UString("Image base check: linked at 0, no relocations"));
            }
            else {
                model->addInfoLine(image, UString("Image base check: linked at 0, has relocations"));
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
                total > linked.size() ? usprintf(" (%u at 0)", (UINT32)(total - linked.size())) : UString();
            msgWarning(AddressMessages::VolumeLinkedElsewhere,
                       images
                           + usprintf(" TE images of the volume are linked for it to lie at %Xh, not %Xh",
                                      address + commonDistance, address)
                           + atZero,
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
                model->addInfoLine(image.index,
                                   distance == 0
                                       ? UString("Image base check: linked where it lies")
                                       : UString("Image base check: linked where it lies after a top swap"));
                if (together && !sharesDistance)
                    msgWarning(AddressMessages::TeLinkedUnlikeOthers,
                               UString("TE image is linked where it lies, but others of its volume aren't"),
                               image.index);
            }
            else {
                model->addInfoLine(image.index,
                                   usprintf("Image base check: linked to lie at %Xh, not %Xh",
                                            image.address + distance, image.address));
                if (!sharesDistance)
                    msgWarning(AddressMessages::TeLinkedElsewhere,
                               usprintf("TE image is linked to lie at %Xh, not %Xh", image.address + distance,
                                        image.address),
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

// The address of an item's first byte: by the mapping of the IBB loader partition it lies in, the AMD bank, or the
// whole image. A loader maps nothing behind it, and the address is 4 GB or above where none is known
UINT64 FfsParser::itemAddress(const UModelIndex & index) const
{
    const UINT64 base = model->base(index);
    UINT64 address = imageState.addressDiff + base;
    for (size_t i = 0; i < imageState.indexesAddressDiffs.size(); i++) {
        const UModelIndex & mapped = imageState.indexesAddressDiffs.at(i).first;
        const UINT64 start = model->base(mapped);
        if (base < start
            || (model->type(mapped) == Types::CpdPartition && base >= start + model->fullSize(mapped)))
            continue;
        address = imageState.indexesAddressDiffs.at(i).second + base;
    }
    return address;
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
            model->addInfo(index,
                           usprintf("Split: %Xh bytes at base %Xh, %Xh bytes at base %Xh\n", ranges[0].second,
                                    ranges[0].first, ranges[1].second, ranges[1].first),
                           false);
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

// The result of a hash the parser computed for a range: not verified for an algorithm it doesn't know
static UINT8 rangeResult(const bool knownAlgorithm, const UByteArray & hash, const PROTECTED_RANGE & range)
{
    if (!knownAlgorithm)
        return IntegrityResults::NotVerified;
    return hash == range.Hash ? IntegrityResults::Valid : IntegrityResults::Invalid;
}

// A Phoenix hash file can list a range with the hash of as many FFh bytes, though the range isn't empty
static bool isEmptyRangeHash(const PROTECTED_RANGE & range)
{
    const UByteArray empty((int)range.Size, '\xFF');
    UByteArray hash((int)range.Hash.size(), '\x00');
    if (range.AlgorithmId == TCG_HASH_ALGORITHM_ID_SHA384)
        sha384(empty.constData(), empty.size(), hash.data());
    else
        sha256(empty.constData(), empty.size(), hash.data());
    return hash == range.Hash;
}

// The end of a volume's files: where the free space at its end starts, or its full size without one
static UINT32 volumeUsedSize(const TreeModel* model, const UModelIndex & volume)
{
    const int rows = model->rowCount(volume);
    if (rows > 0 && model->type(model->index(rows - 1, 0, volume)) == Types::FreeSpace)
        return model->offset(model->index(rows - 1, 0, volume));
    return model->fullSize(volume);
}

// The end of the last VTF below an item, outside of compressed data, or 0 without one
static UINT64 lastVtfEnd(const TreeModel* model, const UModelIndex & index)
{
    const UModelIndex vtf = lastVtfBelow(model, index);
    return vtf.isValid() ? (UINT64)model->base(vtf) + model->fullSize(vtf) : 0;
}

// Phoenix hash file ranges count from the start of the flash image, held by a BIOS region, an image or a
// capsule's raw file. It ends with the last VTF in there, as other data can follow it, or else with the
// container. Its flash maps give its size as the largest end of an area, and those of one container must agree.
// The base of a flash image whose start is cut off lies before the container, and can be negative
static bool phoenixFlashImageBase(const TreeModel* model, const UModelIndex & hashFile, INT64 & base)
{
    for (UModelIndex container = model->parent(hashFile); container.isValid();
         container = model->parent(container)) {
        const UINT8 type = model->type(container);
        const UINT8 subtype = model->subtype(container);
        if (type != Types::Image
            && !(type == Types::Region && subtype == Subtypes::BiosRegion)
            && !(type == Types::File && subtype == EFI_FV_FILETYPE_RAW))
            continue;
        if (model->compressed(container))
            return false;

        // A map is "_FLASH_MAP", a UINT16 count, 4 bytes, then 36-byte entries ending in an area's size and
        // offset. Past a few maps, which real images never hold, they can't all be read, so none is used
        const UByteArray body = model->body(container);
        const ByteReader reader(body);
        const UByteArray signature("_FLASH_MAP", 10);
        UINT64 size = 0;
        UINT32 maps = 0;
        for (int found = body.indexOf(signature); found >= 0; found = body.indexOf(signature, found + 1)) {
            UINT16 count = 0;
            if (!reader.read((UINT64)found + 10, count)
                || count == 0
                || (UINT64)found + 16 + (UINT64)count * 36 > (UINT64)body.size())
                continue;
            if (++maps > MAX_PHOENIX_FLASH_MAPS)
                return false;
            UINT64 end = 0;
            for (UINT16 i = 0; i < count; i++) {
                const UINT64 entry = (UINT64)found + 16 + (UINT64)i * 36;
                UINT32 areaSize = 0, areaOffset = 0;
                (void)reader.read(entry + 28, areaSize);
                (void)reader.read(entry + 32, areaOffset);
                end = std::max(end, (UINT64)areaOffset + areaSize);
            }
            if (end == 0 || end > (UINT64)body.size())
                continue;
            if (size != 0 && size != end)
                return false;
            size = end;
        }
        if (size != 0) {
            const UINT64 bodyStart = (UINT64)model->base(container) + model->header(container).size();
            const UINT64 vtfEnd = lastVtfEnd(model, container);
            const UINT64 flashEnd = vtfEnd != 0 ? vtfEnd : bodyStart + body.size();
            base = (INT64)flashEnd - (INT64)size;
            return true;
        }
    }
    return false;
}

USTATUS FfsParser::checkProtectedRanges(const UModelIndex & index)
{
    // Sanity check
    if (!index.isValid())
        return U_INVALID_PARAMETER;

    // Protected ranges come from the image itself and can point anywhere, only hash ones inside the opened image
    auto protectedRangeOutsideImage = [&](const PROTECTED_RANGE & range, const char* kind) -> bool {
        if ((UINT64)range.Offset + range.Size <= (UINT64)openedImage.size())
            return false;
        msgWarning(
            ProtectedRangeMessages::OutsideImage,
            usprintf("%s protected range [%Xh:%Xh] is outside of the opened image, its hash can't be verified",
                     kind, range.Offset, range.Offset + range.Size),
            index);
        return true;
    };

    // HP's ranges hold the whole BIOS, so they go first and leave the Boot Guard ones their own marking
    checkHpRangeTables(index);
    verifyFormats(*this, index, true);

    // Find BG-protected ranges and the IBB sets they belong to
    UByteArray protectedParts;
    UModelIndex phoenixHashFile;
    INT64 phoenixBase = 0;
    std::set<std::pair<UINT32, UINT32>> phoenixValidRanges;
    std::vector<UINT8> ibbSets;
    bool bgProtectedRangeFound = false;
    for (UINT32 i = 0; i < (UINT32)protectedRanges.size(); i++) {
        if (protectedRanges[i].Type == PROTECTED_RANGE_INTEL_BOOT_GUARD_IBB) {
            bgProtectedRangeFound = true;
            if ((UINT64)protectedRanges[i].Offset >= imageState.addressDiff) {
                protectedRanges[i].Offset -= (UINT32)imageState.addressDiff;
            }
            else {
                msgWarning(ProtectedRangeMessages::OffsetSuspicious, UString("Suspicious protected range offset"),
                           index);
            }
            if (protectedRangeOutsideImage(protectedRanges[i], "IBB")) {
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
        const UINT32 sizes[] = { SHA1_HASH_SIZE, SHA256_HASH_SIZE, SHA384_HASH_SIZE, SHA512_HASH_SIZE,
                                 SM3_HASH_SIZE };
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
            UINT8 hash[SHA512_HASH_SIZE] = { };
            if (algorithms[a] == TCG_HASH_ALGORITHM_ID_SHA1)
                sha1(ibbParts.constData(), ibbParts.size(), hash);
            else if (algorithms[a] == TCG_HASH_ALGORITHM_ID_SHA256)
                sha256(ibbParts.constData(), ibbParts.size(), hash);
            else if (algorithms[a] == TCG_HASH_ALGORITHM_ID_SHA384)
                sha384(ibbParts.constData(), ibbParts.size(), hash);
            else if (algorithms[a] == TCG_HASH_ALGORITHM_ID_SHA512)
                sha512(ibbParts.constData(), ibbParts.size(), hash);
            else
                sm3(ibbParts.constData(), ibbParts.size(), hash);
            UByteArray computed(reinterpret_cast<const char*>(hash), sizes[a]);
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

    // Calculate hashes for vendor-protected ranges
    for (UINT32 i = 0; i < (UINT32)protectedRanges.size(); i++) {
        if (protectedRanges[i].Type == PROTECTED_RANGE_INTEL_BOOT_GUARD_POST_IBB) {
            if (!imageState.dxeCore.isValid()) {
                msgWarning(
                    ProtectedRangeMessages::PostIbbWithoutDxeCore,
                    UString("Can't determine DXE volume offset, post-IBB protected range hash can't be verified"),
                    index);
            }
            else {
                // Offset will be determined as the offset of root volume with first DXE core
                UModelIndex dxeRootVolumeIndex = model->findLastParentOfType(imageState.dxeCore, Types::Volume);
                if (!dxeRootVolumeIndex.isValid()) {
                    msgWarning(ProtectedRangeMessages::PostIbbWithoutDxeVolume,
                               UString("Can't determine DXE volume offset, post-IBB protected range hash can't be "
                                       "verified"),
                               index);
                }
                else {
                    try {
                        protectedRanges[i].Offset = model->base(dxeRootVolumeIndex);
                        protectedRanges[i].Size = model->fullSize(dxeRootVolumeIndex);
                        if (protectedRangeOutsideImage(protectedRanges[i], "Post-IBB"))
                            continue;
                        protectedParts = openedImage.mid(protectedRanges[i].Offset, protectedRanges[i].Size);

                        // Calculate the hash
                        UByteArray hash(SHA512_HASH_SIZE, '\x00');
                        bool knownAlgorithm = true;
                        if (protectedRanges[i].AlgorithmId == TCG_HASH_ALGORITHM_ID_SHA1) {
                            sha1(protectedParts.constData(), protectedParts.size(), hash.data());
                            hash = hash.left(SHA1_HASH_SIZE);
                        }
                        else if (protectedRanges[i].AlgorithmId == TCG_HASH_ALGORITHM_ID_SHA256) {
                            sha256(protectedParts.constData(), protectedParts.size(), hash.data());
                            hash = hash.left(SHA256_HASH_SIZE);
                        }
                        else if (protectedRanges[i].AlgorithmId == TCG_HASH_ALGORITHM_ID_SHA384) {
                            sha384(protectedParts.constData(), protectedParts.size(), hash.data());
                            hash = hash.left(SHA384_HASH_SIZE);
                        }
                        else if (protectedRanges[i].AlgorithmId == TCG_HASH_ALGORITHM_ID_SHA512) {
                            sha512(protectedParts.constData(), protectedParts.size(), hash.data());
                            hash = hash.left(SHA512_HASH_SIZE);
                        }
                        else if (protectedRanges[i].AlgorithmId == TCG_HASH_ALGORITHM_ID_SM3) {
                            sm3(protectedParts.constData(), protectedParts.size(), hash.data());
                            hash = hash.left(SM3_HASH_SIZE);
                        }
                        else {
                            knownAlgorithm = false;
                            msgWarning(
                                ProtectedRangeMessages::PostIbbAlgorithmUnknown,
                                usprintf("Post-IBB protected range [%Xh:%Xh] uses unknown hash algorithm %04Xh",
                                         protectedRanges[i].Offset,
                                         protectedRanges[i].Offset + protectedRanges[i].Size,
                                         protectedRanges[i].AlgorithmId),
                                model->findByBase(protectedRanges[i].Offset));
                        }

                        // Check the hash
                        if (hash != protectedRanges[i].Hash) {
                            msgError(ProtectedRangeMessages::PostIbbHashInvalid,
                                     usprintf("Post-IBB protected range [%Xh:%Xh] hash mismatch, "
                                              "opened image may refuse to boot",
                                              protectedRanges[i].Offset,
                                              protectedRanges[i].Offset + protectedRanges[i].Size),
                                     model->findByBase(protectedRanges[i].Offset));
                        }
                        addIntegrity(protectedRanges[i].Source, IntegrityMechanisms::BootGuardPostIbb,
                                     protectedRanges[i].AlgorithmId,
                                     rangeResult(knownAlgorithm, hash, protectedRanges[i]), ++integrityGroups,
                                     protectedRanges[i].Offset, protectedRanges[i].Size);

                        markProtectedRange(index, protectedRanges[i]);
                    }
                    catch (...) {
                        // Do nothing, this range is likely not found in the image
                    }
                }
            }
        }
        else if (protectedRanges[i].Type == PROTECTED_RANGE_VENDOR_HASH_AMI_V1) {
            if (!imageState.dxeCore.isValid()) {
                msgWarning(
                    ProtectedRangeMessages::AmiV1WithoutDxeCore,
                    UString("Can't determine DXE volume offset, AMI v1 protected range hash can't be verified"),
                    index);
            }
            else {
                // Offset will be determined as the offset of root volume with first DXE core
                UModelIndex dxeRootVolumeIndex = model->findLastParentOfType(imageState.dxeCore, Types::Volume);
                if (!dxeRootVolumeIndex.isValid()) {
                    msgWarning(
                        ProtectedRangeMessages::AmiV1WithoutDxeVolume,
                        UString(
                            "Can't determine DXE volume offset, AMI v1 protected range hash can't be verified"),
                        index);
                }
                else {
                    try {
                        protectedRanges[i].Offset = model->base(dxeRootVolumeIndex);
                        if (protectedRangeOutsideImage(protectedRanges[i], "AMI v1"))
                            continue;
                        protectedParts = openedImage.mid(protectedRanges[i].Offset, protectedRanges[i].Size);

                        UByteArray hash(SHA256_HASH_SIZE, '\x00');
                        sha256(protectedParts.constData(), protectedParts.size(), hash.data());

                        if (hash != protectedRanges[i].Hash) {
                            // The hash covers the volume's files, up to the next 400h. A volume whose files end
                            // elsewhere was changed after the hash was made
                            const UINT32 used = volumeUsedSize(model, dxeRootVolumeIndex);
                            const UString usedPart =
                                (((UINT64)used + 0x3FF) & ~0x3FFULL) == protectedRanges[i].Size
                                ? UString()
                                : usprintf(", the files of the volume end at %Xh", used);
                            msgError(ProtectedRangeMessages::AmiV1HashInvalid,
                                     usprintf("AMI v1 protected range [%Xh:%Xh] hash mismatch, "
                                              "opened image may refuse to boot",
                                              protectedRanges[i].Offset,
                                              protectedRanges[i].Offset + protectedRanges[i].Size)
                                         + usedPart,
                                     model->findByBase(protectedRanges[i].Offset));
                        }
                        addIntegrity(protectedRanges[i].Source, IntegrityMechanisms::AmiV1,
                                     TCG_HASH_ALGORITHM_ID_SHA256, rangeResult(true, hash, protectedRanges[i]),
                                     ++integrityGroups, protectedRanges[i].Offset, protectedRanges[i].Size);

                        markProtectedRange(index, protectedRanges[i]);
                    }
                    catch (...) {
                        // Do nothing, this range is likely not found in the image
                    }
                }
            }
        }
        else if (protectedRanges[i].Type == PROTECTED_RANGE_VENDOR_HASH_AMI_V2) {
            try {
                placeProtectedRange(protectedRanges[i]);
                if (protectedRangeOutsideImage(protectedRanges[i], "AMI v2"))
                    continue;
                protectedParts = openedImage.mid(protectedRanges[i].Offset, protectedRanges[i].Size);

                UByteArray hash(SHA256_HASH_SIZE, '\x00');
                sha256(protectedParts.constData(), protectedParts.size(), hash.data());

                if (hash != protectedRanges[i].Hash) {
                    msgError(
                        ProtectedRangeMessages::AmiV2HashInvalid,
                        usprintf("AMI v2 protected range [%Xh:%Xh] hash mismatch, opened image may refuse to boot",
                                 protectedRanges[i].Offset, protectedRanges[i].Offset + protectedRanges[i].Size),
                        model->findByBase(protectedRanges[i].Offset));
                }
                addIntegrity(protectedRanges[i].Source, IntegrityMechanisms::AmiV2, TCG_HASH_ALGORITHM_ID_SHA256,
                             rangeResult(true, hash, protectedRanges[i]), ++integrityGroups,
                             protectedRanges[i].Offset, protectedRanges[i].Size);

                markProtectedRange(index, protectedRanges[i]);
            }
            catch (...) {
                // Do nothing, this range is likely not found in the image
            }
        }
        else if (protectedRanges[i].Type == PROTECTED_RANGE_VENDOR_HASH_AMI_V3) {
            try {
                placeProtectedRange(protectedRanges[i]);
                bool partsOutside = protectedRangeOutsideImage(protectedRanges[i], "AMI v3");
                std::vector<UINT32> parts(1, i);
                protectedParts = openedImage.mid(protectedRanges[i].Offset, protectedRanges[i].Size);
                markProtectedRange(index, protectedRanges[i]);

                // The parts of one hash file make one hash. An image with a backup boot block holds two files
                if (i + 1 < (UINT32)protectedRanges.size()
                    && protectedRanges[i + 1].Type == PROTECTED_RANGE_VENDOR_HASH_AMI_V3
                    && protectedRanges[i + 1].Source == protectedRanges[i].Source) {
                    placeProtectedRange(protectedRanges[i + 1]);
                    partsOutside |= protectedRangeOutsideImage(protectedRanges[i + 1], "AMI v3");
                    protectedParts += openedImage.mid(protectedRanges[i + 1].Offset, protectedRanges[i + 1].Size);
                    markProtectedRange(index, protectedRanges[i + 1]);
                    parts.push_back(i + 1);

                    // Process third range
                    if (i + 2 < (UINT32)protectedRanges.size()
                        && protectedRanges[i + 2].Type == PROTECTED_RANGE_VENDOR_HASH_AMI_V3
                        && protectedRanges[i + 2].Source == protectedRanges[i].Source) {
                        placeProtectedRange(protectedRanges[i + 2]);
                        partsOutside |= protectedRangeOutsideImage(protectedRanges[i + 2], "AMI v3");
                        protectedParts +=
                            openedImage.mid(protectedRanges[i + 2].Offset, protectedRanges[i + 2].Size);
                        markProtectedRange(index, protectedRanges[i + 2]);
                        parts.push_back(i + 2);

                        // Process fourth range
                        if (i + 3 < (UINT32)protectedRanges.size()
                            && protectedRanges[i + 3].Type == PROTECTED_RANGE_VENDOR_HASH_AMI_V3
                            && protectedRanges[i + 3].Source == protectedRanges[i].Source) {
                            placeProtectedRange(protectedRanges[i + 3]);
                            partsOutside |= protectedRangeOutsideImage(protectedRanges[i + 3], "AMI v3");
                            protectedParts +=
                                openedImage.mid(protectedRanges[i + 3].Offset, protectedRanges[i + 3].Size);
                            markProtectedRange(index, protectedRanges[i + 3]);
                            parts.push_back(i + 3);
                            i += 3; // Skip 3 already processed ranges
                        }
                        else {
                            i += 2; // Skip 2 already processed ranges
                        }
                    }
                    else {
                        i += 1; // Skip 1 already processed range
                    }
                }

                UByteArray hash(SHA256_HASH_SIZE, '\x00');
                sha256(protectedParts.constData(), protectedParts.size(), hash.data());
                if (!partsOutside && hash != protectedRanges[i].Hash) {
                    msgError(ProtectedRangeMessages::AmiV3HashInvalid,
                             UString("AMI v3 protected ranges hash mismatch, opened image may refuse to boot"));
                }

                // The parts are one check, which isn't checked when a part lies outside the image, and only the
                // parts inside are bytes of the image
                const UINT8 result =
                    partsOutside ? IntegrityResults::NotVerified : rangeResult(true, hash, protectedRanges[i]);
                const UINT32 group = ++integrityGroups;
                for (size_t p = 0; p < parts.size(); p++) {
                    const PROTECTED_RANGE & part = protectedRanges[parts[p]];
                    if ((UINT64)part.Offset + part.Size <= (UINT64)openedImage.size())
                        addIntegrity(part.Source, IntegrityMechanisms::AmiV3, TCG_HASH_ALGORITHM_ID_SHA256, result,
                                     group, part.Offset, part.Size);
                }
            }
            catch (...) {
                // Do nothing, this range is likely not found in the image
            }
        }
        else if (protectedRanges[i].Type == PROTECTED_RANGE_VENDOR_HASH_PHOENIX) {
            try {
                // The ranges of one hash file are next to each other, so its flash image is found once
                if (protectedRanges[i].Source != phoenixHashFile) {
                    phoenixHashFile = protectedRanges[i].Source;
                    phoenixValidRanges.clear();
                    if (!phoenixFlashImageBase(model, phoenixHashFile, phoenixBase))
                        phoenixBase = (INT64)imageState.protectedRegionsBase;
                }
                // A range that starts before the image wraps to an offset far past its end, so it is outside too
                protectedRanges[i].Offset += (UINT32)phoenixBase;
                if (protectedRangeOutsideImage(protectedRanges[i], "Phoenix"))
                    continue;
                protectedParts = openedImage.mid(protectedRanges[i].Offset, protectedRanges[i].Size);

                UByteArray hash(SHA384_HASH_SIZE, '\x00');
                if (protectedRanges[i].AlgorithmId == TCG_HASH_ALGORITHM_ID_SHA384) {
                    sha384(protectedParts.constData(), protectedParts.size(), hash.data());
                }
                else {
                    sha256(protectedParts.constData(), protectedParts.size(), hash.data());
                    hash = hash.left(SHA256_HASH_SIZE);
                }

                // Some files list a range twice, the second time with the hash of as many erased bytes. The first
                // entry proves such a range
                const std::pair<UINT32, UINT32> place(protectedRanges[i].Offset, protectedRanges[i].Size);
                const bool emptyHash = hash != protectedRanges[i].Hash && isEmptyRangeHash(protectedRanges[i]);
                if (hash == protectedRanges[i].Hash) {
                    phoenixValidRanges.insert(place);
                }
                else if (!emptyHash || phoenixValidRanges.count(place) == 0) {
                    msgError(ProtectedRangeMessages::PhoenixHashInvalid,
                             usprintf("Phoenix protected range [%Xh:%Xh]", place.first, place.first + place.second)
                                 + UString(emptyHash ? " isn't empty, but its hash is the one of an empty range"
                                                     : " hash mismatch, opened image may refuse to boot"),
                             model->findByBase(place.first));
                }
                addIntegrity(protectedRanges[i].Source, IntegrityMechanisms::Phoenix,
                             protectedRanges[i].AlgorithmId, rangeResult(true, hash, protectedRanges[i]),
                             ++integrityGroups, protectedRanges[i].Offset, protectedRanges[i].Size);

                markProtectedRange(index, protectedRanges[i]);
            }
            catch (...) {
                // Do nothing, this range is likely not found in the image
            }
        }
        else if (protectedRanges[i].Type == PROTECTED_RANGE_VENDOR_HASH_MICROSOFT_PMDA) {
            try {
                placeProtectedRange(protectedRanges[i]);
                if (protectedRangeOutsideImage(protectedRanges[i], "Microsoft PMDA"))
                    continue;
                protectedParts = openedImage.mid(protectedRanges[i].Offset, protectedRanges[i].Size);

                // Calculate the hash
                UByteArray hash(SHA512_HASH_SIZE, '\x00');
                bool knownAlgorithm = true;
                if (protectedRanges[i].AlgorithmId == TCG_HASH_ALGORITHM_ID_SHA1) {
                    sha1(protectedParts.constData(), protectedParts.size(), hash.data());
                    hash = hash.left(SHA1_HASH_SIZE);
                }
                else if (protectedRanges[i].AlgorithmId == TCG_HASH_ALGORITHM_ID_SHA256) {
                    sha256(protectedParts.constData(), protectedParts.size(), hash.data());
                    hash = hash.left(SHA256_HASH_SIZE);
                }
                else if (protectedRanges[i].AlgorithmId == TCG_HASH_ALGORITHM_ID_SHA384) {
                    sha384(protectedParts.constData(), protectedParts.size(), hash.data());
                    hash = hash.left(SHA384_HASH_SIZE);
                }
                else if (protectedRanges[i].AlgorithmId == TCG_HASH_ALGORITHM_ID_SHA512) {
                    sha512(protectedParts.constData(), protectedParts.size(), hash.data());
                    hash = hash.left(SHA512_HASH_SIZE);
                }
                else if (protectedRanges[i].AlgorithmId == TCG_HASH_ALGORITHM_ID_SM3) {
                    sm3(protectedParts.constData(), protectedParts.size(), hash.data());
                    hash = hash.left(SM3_HASH_SIZE);
                }
                else {
                    knownAlgorithm = false;
                    msgWarning(
                        ProtectedRangeMessages::MicrosoftAlgorithmUnknown,
                        usprintf("Microsoft PMDA protected range [%Xh:%Xh] uses unknown hash algorithm %04Xh",
                                 protectedRanges[i].Offset, protectedRanges[i].Offset + protectedRanges[i].Size,
                                 protectedRanges[i].AlgorithmId),
                        model->findByBase(protectedRanges[i].Offset));
                }

                // Check the hash
                if (knownAlgorithm && hash != protectedRanges[i].Hash) {
                    msgError(ProtectedRangeMessages::MicrosoftHashInvalid,
                             usprintf("Microsoft PMDA protected range [%Xh:%Xh] hash mismatch, "
                                      "opened image may refuse to boot",
                                      protectedRanges[i].Offset,
                                      protectedRanges[i].Offset + protectedRanges[i].Size),
                             model->findByBase(protectedRanges[i].Offset));
                }
                addIntegrity(protectedRanges[i].Source, IntegrityMechanisms::MicrosoftPmda,
                             protectedRanges[i].AlgorithmId, rangeResult(knownAlgorithm, hash, protectedRanges[i]),
                             ++integrityGroups, protectedRanges[i].Offset, protectedRanges[i].Size);

                markProtectedRange(index, protectedRanges[i]);
            }
            catch (...) {
                // Do nothing, this range is likely not found in the image
            }
        }
        else if (protectedRanges[i].Type == PROTECTED_RANGE_VENDOR_HASH_INSYDE) {
            try {
                placeProtectedRange(protectedRanges[i]);
                if (protectedRangeOutsideImage(protectedRanges[i], "Insyde"))
                    continue;
                protectedParts = openedImage.mid(protectedRanges[i].Offset, protectedRanges[i].Size);

                UByteArray hash(SHA256_HASH_SIZE, '\x00');
                sha256(protectedParts.constData(), protectedParts.size(), hash.data());

                if (hash != protectedRanges[i].Hash) {
                    msgError(
                        ProtectedRangeMessages::InsydeHashInvalid,
                        usprintf("Insyde protected range [%Xh:%Xh] hash mismatch, opened image may refuse to boot",
                                 protectedRanges[i].Offset, protectedRanges[i].Offset + protectedRanges[i].Size),
                        model->findByBase(protectedRanges[i].Offset));
                }
                addIntegrity(protectedRanges[i].Source, IntegrityMechanisms::Insyde, TCG_HASH_ALGORITHM_ID_SHA256,
                             rangeResult(true, hash, protectedRanges[i]), ++integrityGroups,
                             protectedRanges[i].Offset, protectedRanges[i].Size);

                markProtectedRange(index, protectedRanges[i]);
            }
            catch (...) {
                // Do nothing, this range is likely not found in the image
            }
        }
    }

    return U_SUCCESS;
}

// Where the addresses of a vendor's protected range count from: each bank of an AMD image has a mapping of its
// own, and the hash file or flash map listing the range can lie in decompressed data
UINT64 FfsParser::protectedRangeAddressDiff(const PROTECTED_RANGE & range) const
{
    UModelIndex source = range.Source;
    while (source.isValid() && model->compressed(source))
        source = model->parent(source);
    return source.isValid() ? itemAddress(source) - model->base(source) : imageState.addressDiff;
}

// Turns the address of a vendor's protected range into its offset in the opened image
void FfsParser::placeProtectedRange(PROTECTED_RANGE & range) const
{
    range.Offset -= (UINT32)protectedRangeAddressDiff(range);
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
            || protectedRangeAddressDiff(protectedRanges[i]) < 0x100000000ULL)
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

// An 80-byte AMI hash file is v2, or v3 without the last 32 reserved bytes. The dword at 36 is the second segment
// base in v3, 0 or above the first, and the size of the first range in v2; the v3 file ends in 16 bytes of FFh
static bool isShortAmiV3HashFile(const UByteArray & body)
{
    const ByteReader reader(body);
    UINT32 firstBase = 0, secondBase = 0;
    if (body.size() != sizeof(PROTECTED_RANGE_VENDOR_HASH_FILE_HEADER_AMI_V2)
        || !reader.read(offsetof(PROTECTED_RANGE_VENDOR_HASH_FILE_HEADER_AMI_V3, FvMainSegmentBase), firstBase)
        || !reader.read(offsetof(PROTECTED_RANGE_VENDOR_HASH_FILE_HEADER_AMI_V3, FvMainSegmentBase) + 4,
                        secondBase)
        || (secondBase != 0 && secondBase <= firstBase))
        return false;
    return body.mid(body.size() - 16) == UByteArray(16, '\xFF');
}

// A Phoenix hash file entry: the hash of a range and where the range is in the flash image
struct PhoenixHashEntry {
    UByteArray hash;
    UINT32 base;
    UINT32 size;
};

// Reads the Phoenix hash file entries as entries of one hash size. Only with the right size are some of them
// used, with Base and Size not FFFFFFFFh or 0, and do the ranges of all those lie inside an image of imageSize
template <typename Entry>
static bool readPhoenixHashEntries(const ByteReader & reader, const UINT32 count, const UINT64 imageSize,
                                   std::vector<PhoenixHashEntry> & found)
{
    std::vector<Entry> entries;
    if (!reader.readArray(sizeof(PROTECTED_RANGE_VENDOR_HASH_FILE_HEADER_PHOENIX), count, entries))
        return false;
    bool used = false;
    found.clear();
    for (size_t i = 0; i < entries.size(); i++) {
        const Entry & entry = entries[i];
        if (entry.Base != 0xFFFFFFFF && entry.Size != 0 && entry.Size != 0xFFFFFFFF) {
            if ((UINT64)entry.Base + entry.Size > imageSize)
                return false;
            used = true;
        }
        const PhoenixHashEntry read = { UByteArray(reinterpret_cast<const char*>(entry.Hash), sizeof(entry.Hash)),
                                        entry.Base, entry.Size };
        found.push_back(read);
    }
    return used;
}

USTATUS FfsParser::parseVendorHashFile(const UByteArray & fileGuid, const UModelIndex & index)
{
    // Check sanity
    if (!index.isValid()) {
        return U_INVALID_PARAMETER;
    }

    const UByteArray body = model->body(index);
    const ByteReader reader(body);
    UINT32 size = (UINT32)body.size();
    if (fileGuid == PROTECTED_RANGE_VENDOR_HASH_FILE_GUID_PHOENIX) {
        PROTECTED_RANGE_VENDOR_HASH_FILE_HEADER_PHOENIX header;
        if (!reader.read(0, header)
            || !reader.fits(sizeof(header),
                            (UINT64)header.NumEntries * sizeof(PROTECTED_RANGE_VENDOR_HASH_FILE_ENTRY))) {
            msgError(PhoenixMessages::HashFileUnknown,
                     UString("Unknown or corrupted Phoenix protected ranges hash file"), index);
        }
        else if (header.Signature == BG_VENDOR_HASH_FILE_SIGNATURE_PHOENIX && header.NumEntries > 0) {
            // The entries hold SHA-256 or SHA-384 hashes, the size for which their ranges lie in the image tells
            std::vector<PhoenixHashEntry> sha256Entries, sha384Entries;
            const bool sha256Fits = readPhoenixHashEntries<PROTECTED_RANGE_VENDOR_HASH_FILE_ENTRY>(
                reader, header.NumEntries, openedImage.size(), sha256Entries);
            const bool sha384Fits = readPhoenixHashEntries<PROTECTED_RANGE_VENDOR_HASH_FILE_ENTRY_SHA384>(
                reader, header.NumEntries, openedImage.size(), sha384Entries);
            if (sha256Fits == sha384Fits) {
                msgWarning(PhoenixMessages::HashFileLayoutUnclear,
                           usprintf("Phoenix protected ranges hash file entries fit %s the SHA-256 %s the SHA-384 "
                                    "layout, no hash is checked",
                                    sha256Fits ? "both" : "neither", sha256Fits ? "and" : "nor"),
                           index);
            }
            else {
                const std::vector<PhoenixHashEntry> & entries = sha256Fits ? sha256Entries : sha384Entries;
                const UINT16 algorithm = sha256Fits ? TCG_HASH_ALGORITHM_ID_SHA256 : TCG_HASH_ALGORITHM_ID_SHA384;
                for (size_t i = 0; i < entries.size(); i++) {
                    const PhoenixHashEntry & entry = entries[i];
                    if (entry.base != 0xFFFFFFFF && entry.size != 0 && entry.size != 0xFFFFFFFF) {
                        PROTECTED_RANGE range = { };
                        range.Offset = entry.base;
                        range.Size = entry.size;
                        range.AlgorithmId = algorithm;
                        range.Hash = entry.hash;
                        range.Type = PROTECTED_RANGE_VENDOR_HASH_PHOENIX;
                        range.Source = index;
                        protectedRanges.push_back(range);
                    }
                }

                securityInfo += usprintf("Phoenix hash file found at base %08Xh\nHash algorithm: %s\n"
                                         "Protected ranges:\n",
                                         model->base(index), sha256Fits ? "SHA-256" : "SHA-384");
                for (size_t i = 0; i < entries.size(); i++) {
                    securityInfo +=
                        usprintf("Relative offset: %08Xh Size: %Xh\nHash: ", entries[i].base, entries[i].size);
                    for (int j = 0; j < entries[i].hash.size(); j++)
                        securityInfo += usprintf("%02X", (UINT8)entries[i].hash[j]);
                    securityInfo += "\n";
                }
            }
        }

        model->setText(index, UString("Phoenix protected ranges hash file"));
    }
    else if (fileGuid == PROTECTED_RANGE_VENDOR_HASH_FILE_GUID_AMI
             || fileGuid == PROTECTED_RANGE_VENDOR_HASH_FILE_GUID_AMI_VOLUMES
             || fileGuid == PROTECTED_RANGE_VENDOR_HASH_FILE_GUID_AMI_VOLUMES2) {
        UModelIndex fileIndex = model->parent(index);
        // The hash files of other volumes than FV_MAIN come in the v2 layout only
        const bool fvMain = fileGuid == PROTECTED_RANGE_VENDOR_HASH_FILE_GUID_AMI;
        // A hash file of FFh only was left for a build tool to fill in, and protects nothing
        if (size > 0 && getPaddingType(body) == Subtypes::OnePadding) {
            securityInfo += usprintf("AMI protected ranges hash file found at base %08Xh is not filled in\n",
                                     model->base(fileIndex));
            model->setText(fileIndex, UString("AMI protected ranges hash file, not filled in"));
        }
        else if (fvMain && size == sizeof(PROTECTED_RANGE_VENDOR_HASH_FILE_HEADER_AMI_V1)) {
            securityInfo += usprintf("AMI protected ranges hash file v1 found at base %08Xh\nProtected range:\n",
                                     model->base(fileIndex));
            PROTECTED_RANGE_VENDOR_HASH_FILE_HEADER_AMI_V1 entry;
            (void)reader.read(0, entry);
            securityInfo += usprintf("Size: %Xh\nHash (SHA256): ", entry.Size);
            for (UINT8 i = 0; i < sizeof(entry.Hash); i++) {
                securityInfo += usprintf("%02X", entry.Hash[i]);
            }
            securityInfo += "\n";

            if (entry.Size != 0 && entry.Size != 0xFFFFFFFF) {
                PROTECTED_RANGE range = { };
                range.Offset = 0;
                range.Size = entry.Size;
                range.AlgorithmId = TCG_HASH_ALGORITHM_ID_SHA256;
                range.Hash = UByteArray(reinterpret_cast<const char*>(entry.Hash), sizeof(entry.Hash));
                range.Type = PROTECTED_RANGE_VENDOR_HASH_AMI_V1;
                range.Source = index;
                protectedRanges.push_back(range);
            }

            model->setText(fileIndex, UString("AMI v1 protected ranges hash file"));
        }
        else if (size == sizeof(PROTECTED_RANGE_VENDOR_HASH_FILE_HEADER_AMI_V2)
                 && (!fvMain || !isShortAmiV3HashFile(body))) {
            PROTECTED_RANGE_VENDOR_HASH_FILE_HEADER_AMI_V2 entry;
            (void)reader.read(0, entry);

            securityInfo += usprintf("AMI v2 protected ranges hash file found at base %08Xh\nProtected ranges:",
                                     model->base(fileIndex));
            securityInfo +=
                usprintf("\nAddress: %08Xh, Size: %Xh\nHash (SHA256): ", entry.Hash0.Base, entry.Hash0.Size);
            for (UINT8 j = 0; j < sizeof(entry.Hash0.Hash); j++) {
                securityInfo += usprintf("%02X", entry.Hash0.Hash[j]);
            }
            securityInfo +=
                usprintf("\nAddress: %08Xh, Size: %Xh\nHash (SHA256): ", entry.Hash1.Base, entry.Hash1.Size);
            for (UINT8 j = 0; j < sizeof(entry.Hash1.Hash); j++) {
                securityInfo += usprintf("%02X", entry.Hash1.Hash[j]);
            }
            securityInfo += "\n";

            if (entry.Hash0.Base != 0xFFFFFFFF && entry.Hash0.Size != 0 && entry.Hash0.Size != 0xFFFFFFFF) {
                PROTECTED_RANGE range = { };
                range.Offset = entry.Hash0.Base;
                range.Size = entry.Hash0.Size;
                range.AlgorithmId = TCG_HASH_ALGORITHM_ID_SHA256;
                range.Hash = UByteArray(reinterpret_cast<const char*>(entry.Hash0.Hash), sizeof(entry.Hash0.Hash));
                range.Type = PROTECTED_RANGE_VENDOR_HASH_AMI_V2;
                range.Source = index;
                protectedRanges.push_back(range);
            }

            if (entry.Hash1.Base != 0xFFFFFFFF && entry.Hash1.Size != 0 && entry.Hash1.Size != 0xFFFFFFFF) {
                PROTECTED_RANGE range = { };
                range.Offset = entry.Hash1.Base;
                range.Size = entry.Hash1.Size;
                range.AlgorithmId = TCG_HASH_ALGORITHM_ID_SHA256;
                range.Hash = UByteArray(reinterpret_cast<const char*>(entry.Hash1.Hash), sizeof(entry.Hash1.Hash));
                range.Type = PROTECTED_RANGE_VENDOR_HASH_AMI_V2;
                range.Source = index;
                protectedRanges.push_back(range);
            }

            model->setText(fileIndex, UString("AMI v2 protected ranges hash file"));
        }
        else if (fvMain
                 && (size == sizeof(PROTECTED_RANGE_VENDOR_HASH_FILE_HEADER_AMI_V3)
                     || isShortAmiV3HashFile(body))) {
            // The short layout reads as the long one with its reserved bytes
            PROTECTED_RANGE_VENDOR_HASH_FILE_HEADER_AMI_V3 entry;
            const UByteArray padded = body + UByteArray(sizeof(entry) - size, '\xFF');
            (void)ByteReader(padded).read(0, entry);
            securityInfo += usprintf("AMI v3 protected ranges hash file found at base %08Xh\nProtected ranges:",
                                     model->base(fileIndex));
            securityInfo += usprintf("\nFV base segment 0 address: %08Xh, Size: %Xh", entry.FvMainSegmentBase[0],
                                     entry.FvMainSegmentSize[0]);
            securityInfo += usprintf("\nFV base segment 1 address: %08Xh, Size: %Xh", entry.FvMainSegmentBase[1],
                                     entry.FvMainSegmentSize[1]);
            securityInfo += usprintf("\nFV base segment 2 address: %08Xh, Size: %Xh", entry.FvMainSegmentBase[2],
                                     entry.FvMainSegmentSize[2]);
            securityInfo +=
                usprintf("\nNested FV base address: %08Xh, Size: %Xh", entry.NestedFvBase, entry.NestedFvSize);
            securityInfo += usprintf("\nHash (SHA256): ");
            for (UINT8 j = 0; j < sizeof(entry.Hash); j++) {
                securityInfo += usprintf("%02X", entry.Hash[j]);
            }
            securityInfo += "\n";

            if (entry.FvMainSegmentBase[0] != 0xFFFFFFFF
                && entry.FvMainSegmentSize[0] != 0
                && entry.FvMainSegmentSize[0] != 0xFFFFFFFF) {
                PROTECTED_RANGE range = { };
                range.Offset = entry.FvMainSegmentBase[0];
                range.Size = entry.FvMainSegmentSize[0];
                range.AlgorithmId = TCG_HASH_ALGORITHM_ID_SHA256;
                range.Hash = UByteArray(reinterpret_cast<const char*>(entry.Hash), sizeof(entry.Hash));
                range.Type = PROTECTED_RANGE_VENDOR_HASH_AMI_V3;
                range.Source = index;
                protectedRanges.push_back(range);
            }

            if (entry.FvMainSegmentBase[1] != 0xFFFFFFFF
                && entry.FvMainSegmentSize[1] != 0
                && entry.FvMainSegmentSize[1] != 0xFFFFFFFF) {
                PROTECTED_RANGE range = { };
                range.Offset = entry.FvMainSegmentBase[1];
                range.Size = entry.FvMainSegmentSize[1];
                range.AlgorithmId = TCG_HASH_ALGORITHM_ID_SHA256;
                range.Hash = UByteArray(reinterpret_cast<const char*>(entry.Hash), sizeof(entry.Hash));
                range.Type = PROTECTED_RANGE_VENDOR_HASH_AMI_V3;
                range.Source = index;
                protectedRanges.push_back(range);
            }

            if (entry.FvMainSegmentBase[2] != 0xFFFFFFFF
                && entry.FvMainSegmentSize[2] != 0
                && entry.FvMainSegmentSize[2] != 0xFFFFFFFF) {
                PROTECTED_RANGE range = { };
                range.Offset = entry.FvMainSegmentBase[2];
                range.Size = entry.FvMainSegmentSize[2];
                range.AlgorithmId = TCG_HASH_ALGORITHM_ID_SHA256;
                range.Hash = UByteArray(reinterpret_cast<const char*>(entry.Hash), sizeof(entry.Hash));
                range.Type = PROTECTED_RANGE_VENDOR_HASH_AMI_V3;
                range.Source = index;
                protectedRanges.push_back(range);
            }

            if (entry.NestedFvBase != 0xFFFFFFFF && entry.NestedFvSize != 0 && entry.NestedFvSize != 0xFFFFFFFF) {
                PROTECTED_RANGE range = { };
                range.Offset = entry.NestedFvBase;
                range.Size = entry.NestedFvSize;
                range.AlgorithmId = TCG_HASH_ALGORITHM_ID_SHA256;
                range.Hash = UByteArray(reinterpret_cast<const char*>(entry.Hash), sizeof(entry.Hash));
                range.Type = PROTECTED_RANGE_VENDOR_HASH_AMI_V3;
                range.Source = index;
                protectedRanges.push_back(range);
            }

            model->setText(fileIndex, UString("AMI v3 protected ranges hash file"));
        }
        else {
            msgError(AmiMessages::HashFileUnknown, UString("Unknown or corrupted AMI protected ranges hash file"),
                     fileIndex);
        }
    }

    return U_SUCCESS;
}

// A volume with a file system GUID of all zeros is an Apple microcode volume only with the layout of those: empty
// bytes from the header up to 100h, then a microcode update
bool FfsParser::isZeroGuidMicrocodeVolume(const UByteArray & volume, const UINT16 headerLength)
{
    const ByteReader reader(volume);
    INTEL_MICROCODE_HEADER ucodeHeader;
    return headerLength < EFI_APPLE_MICROCODE_VOLUME_HEADER_SIZE
        && isUniformByte(volume.mid(headerLength, EFI_APPLE_MICROCODE_VOLUME_HEADER_SIZE - headerLength), 0xFF)
        && reader.read(EFI_APPLE_MICROCODE_VOLUME_HEADER_SIZE, ucodeHeader)
        && intelMicrocodeHeaderValid(&ucodeHeader);
}

USTATUS FfsParser::parseMicrocodeVolumeBody(const UModelIndex & index)
{
    const UINT32 headerSize = model->headerSize(index);
    const UINT32 bodySize = model->bodySize(index);
    UINT32 offset = 0;
    USTATUS result = U_SUCCESS;

    while (true) {
        // Parse current microcode
        UModelIndex currentMicrocode;
        UByteArray ucode = model->body(index).mid(offset);

        // Check for empty area
        if (getPaddingType(ucode) != Subtypes::DataPadding) {
            result = U_INVALID_MICROCODE;
        }
        else {
            result = parseIntelMicrocodeHeader(ucode, headerSize + offset, index, currentMicrocode);
        }

        // Add the rest as padding
        if (result) {
            if (offset < bodySize) {
                // Add tree item
                addPadding(model, headerSize + offset, ucode, index);
            }
            return U_SUCCESS;
        }

        // Get to next candidate
        offset += model->fullSize(currentMicrocode);
        if (offset >= bodySize)
            break;
    }
    return U_SUCCESS;
}

USTATUS FfsParser::parseIntelMicrocodeHeader(const UByteArray & microcode, const UINT32 localOffset,
                                             const UModelIndex & parent, UModelIndex & index)
{
    // We have enough data to fit the header
    INTEL_MICROCODE_HEADER ucodeHeader;
    if (!ByteReader(microcode).read(0, ucodeHeader)) {
        return U_INVALID_MICROCODE;
    }

    if (!intelMicrocodeHeaderValid(&ucodeHeader)) {
        return U_INVALID_MICROCODE;
    }

    // We have enough data to fit the whole TotalSize
    if ((UINT32)microcode.size() < ucodeHeader.TotalSize) {
        return U_INVALID_MICROCODE;
    }

    // Valid microcode found
    UINT32 dataSize = ucodeHeader.DataSize;
    if (dataSize == 0) {
        dataSize = INTEL_MICROCODE_REAL_DATA_SIZE_ON_ZERO;
    }

    // Cross check DataSize and TotalSize
    if (ucodeHeader.TotalSize < sizeof(INTEL_MICROCODE_HEADER) + dataSize) {
        return U_INVALID_MICROCODE;
    }

    // Recalculate the whole microcode checksum, on a copy that has the header with its checksum zeroed
    INTEL_MICROCODE_HEADER tempUcodeHeader = ucodeHeader;
    tempUcodeHeader.Checksum = 0;
    UByteArray tempMicrocode = microcode.left(ucodeHeader.TotalSize);
    memcpy(tempMicrocode.data(), &tempUcodeHeader, sizeof(tempUcodeHeader));
    UINT32 calculated =
        calculateChecksum32(reinterpret_cast<const UINT32*>(tempMicrocode.constData()), ucodeHeader.TotalSize);
    bool msgInvalidChecksum = (ucodeHeader.Checksum != calculated);

    // Construct header, body and tail
    UByteArray header = microcode.left(sizeof(INTEL_MICROCODE_HEADER));
    UByteArray body = microcode.mid(sizeof(INTEL_MICROCODE_HEADER), dataSize);
    UByteArray tail;

    // Check if the tail is present
    if (ucodeHeader.TotalSize > sizeof(INTEL_MICROCODE_HEADER) + dataSize) {
        tail = microcode.mid(sizeof(INTEL_MICROCODE_HEADER) + dataSize,
                             ucodeHeader.TotalSize - (sizeof(INTEL_MICROCODE_HEADER) + dataSize));
    }

    // Check if we have extended header in the tail
    UString extendedHeaderInfo;
    bool msgUnknownOrDamagedMicrocodeTail = false;
    const ByteReader tailReader(tail);
    INTEL_MICROCODE_EXTENDED_HEADER extendedHeader;
    if (tailReader.read(0, extendedHeader)) {
        // Reserved bytes are all zeroes
        bool extendedReservedBytesValid = true;
        for (UINT8 i = 0; i < sizeof(extendedHeader.Reserved); i++) {
            if (extendedHeader.Reserved[i] != 0x00) {
                extendedReservedBytesValid = false;
                break;
            }
        }

        // We have more than 0 entries and they are all in the tail,
        // checked in 64 bits, as an entry count from the image can overflow a 32-bit size_t
        std::vector<INTEL_MICROCODE_EXTENDED_HEADER_ENTRY> entries;
        if (extendedReservedBytesValid
            && extendedHeader.EntryCount > 0
            && (UINT64)tail.size()
                == sizeof(INTEL_MICROCODE_EXTENDED_HEADER)
                    + (UINT64)extendedHeader.EntryCount * sizeof(INTEL_MICROCODE_EXTENDED_HEADER_ENTRY)
            && tailReader.readArray(sizeof(INTEL_MICROCODE_EXTENDED_HEADER), extendedHeader.EntryCount, entries)) {
            // Recalculate extended header checksum, on a copy of the tail with that checksum zeroed
            INTEL_MICROCODE_EXTENDED_HEADER tempExtendedHeader = extendedHeader;
            tempExtendedHeader.Checksum = 0;
            UByteArray tempTail = tail;
            memcpy(tempTail.data(), &tempExtendedHeader, sizeof(tempExtendedHeader));
            UINT32 extendedCalculated = calculateChecksum32(reinterpret_cast<const UINT32*>(tempTail.constData()),
                                                            (UINT32)tempTail.size());

            // Each entry's checksum is the one of the header with its CPU signature and platform IDs, and the
            // data. The checksum of the data is the same for all entries, so the data is summed only once.
            const UINT32* microcodeData =
                reinterpret_cast<const UINT32*>(tempMicrocode.constData() + sizeof(INTEL_MICROCODE_HEADER));
            const UINT32 dataCalculated = calculateChecksum32(microcodeData, dataSize);

            extendedHeaderInfo = usprintf("\nExtended header entries: %u\nExtended header checksum: %08Xh, ",
                                          extendedHeader.EntryCount, extendedHeader.Checksum)
                + (extendedHeader.Checksum == extendedCalculated
                       ? UString("valid")
                       : usprintf("invalid, should be %08Xh", extendedCalculated));

            // Real updates carry a few entries, but the count is bounded only by the tail size, so a large one
            // made the info text over a hundred megabytes long. The first entries are listed, the rest counted.
            const UINT32 listedEntries = 16;
            UINT32 invalidUnlisted = 0;
            for (UINT32 i = 0; i < extendedHeader.EntryCount; i++) {
                const INTEL_MICROCODE_EXTENDED_HEADER_ENTRY & entry = entries[i];

                // Recalculate checksum after patching the header of the copy
                tempUcodeHeader.PlatformIds = entry.PlatformIds;
                tempUcodeHeader.ProcessorSignature = entry.ProcessorSignature;
                memcpy(tempMicrocode.data(), &tempUcodeHeader, sizeof(tempUcodeHeader));
                const UINT32 entryCalculated = dataCalculated
                    + calculateChecksum32(reinterpret_cast<const UINT32*>(tempMicrocode.constData()),
                                          sizeof(INTEL_MICROCODE_HEADER));
                if (i >= listedEntries) {
                    if (entry.Checksum != entryCalculated)
                        invalidUnlisted++;
                    continue;
                }

                extendedHeaderInfo +=
                    usprintf("\nCPU signature #%u: %08Xh\nCPU platform ID #%u: %08Xh\n"
                             "Checksum #%u: %08Xh, ",
                             i + 1, entry.ProcessorSignature, i + 1, entry.PlatformIds, i + 1, entry.Checksum)
                    + (entry.Checksum == entryCalculated ? UString("valid")
                                                         : usprintf("invalid, should be %08Xh", entryCalculated));
            }
            if (extendedHeader.EntryCount > listedEntries) {
                extendedHeaderInfo += usprintf("\n%u more entries not listed, %u of them with invalid checksums",
                                               extendedHeader.EntryCount - listedEntries, invalidUnlisted);
            }
        }
        else {
            msgUnknownOrDamagedMicrocodeTail = true;
        }
    }
    else if (tail.size() != 0) {
        msgUnknownOrDamagedMicrocodeTail = true;
    }

    // Get microcode binary
    UByteArray microcodeBinary = microcode.left(ucodeHeader.TotalSize);

    // Add info
    UString name("Intel microcode");
    UString info =
        usprintf(
            "Date: %02X.%02X.%04x\nCPU signature: %08Xh\nRevision: %08Xh\nMinimal update revision: %08Xh\nCPU platform ID: %08Xh\nChecksum: %08Xh, ",
            ucodeHeader.DateDay, ucodeHeader.DateMonth, ucodeHeader.DateYear, ucodeHeader.ProcessorSignature,
            ucodeHeader.UpdateRevision, ucodeHeader.UpdateRevisionMin, ucodeHeader.PlatformIds,
            ucodeHeader.Checksum)
        + (ucodeHeader.Checksum == calculated ? UString("valid")
                                              : usprintf("invalid, should be %08Xh", calculated))
        + extendedHeaderInfo;

    // Add tree item
    index = model->addItem(localOffset, Types::IntelMicrocode, 0, name, UString(), info, UByteArray(),
                           microcodeBinary, UByteArray(), Fixed, parent);
    if (msgInvalidChecksum)
        msgError(MicrocodeMessages::ChecksumInvalid,
                 usprintf("Invalid microcode checksum %08Xh, should be %08Xh", ucodeHeader.Checksum, calculated),
                 index);
    if (msgUnknownOrDamagedMicrocodeTail)
        msgError(MicrocodeMessages::ExtendedHeaderUnknown,
                 usprintf("Extended header of size %Xh (%u) found, but it's damaged or has unknown format",
                          (UINT32)tail.size(), (UINT32)tail.size()),
                 index);

    // No need to parse the body further for now
    return U_SUCCESS;
}

USTATUS FfsParser::searchForAmdMicrocode(const UModelIndex & index)
{
    UModelIndex fileIndex = model->parent(index);
    if (!fileIndex.isValid()) {
        return U_INVALID_PARAMETER;
    }

    if (model->type(fileIndex) != Types::File) {
        return U_INVALID_PARAMETER;
    }

    UByteArray fileHeader = model->header(fileIndex);
    if ((UINT32)fileHeader.size() < sizeof(EFI_GUID)) {
        return U_INVALID_PARAMETER;
    }

    USTATUS status = U_ITEM_NOT_FOUND;

    UByteArray fileGuid = UByteArray(fileHeader.constData(), sizeof(EFI_GUID));
    if (fileGuid != AMD_MICROCODE_FILE_GUID) {
        return status;
    }

    UByteArray body = model->body(index);
    UINT32 dataSize = (UINT32)body.size();
    if (dataSize < sizeof(AMD_MICROCODE_HEADER)) {
        return U_INVALID_PARAMETER;
    }

    // Patches become children of the image section, bytes between them become padding
    const UINT32 headerSize = model->headerSize(index);
    UINT32 paddingOffset = 0;
    const ByteReader reader(body);
    for (UINT32 offset = 0; offset <= dataSize - sizeof(AMD_MICROCODE_HEADER); offset++) {
        AMD_MICROCODE_HEADER ucodeHeader;
        if (!reader.read(offset, ucodeHeader) || !amdMicrocodeHeaderValid(&ucodeHeader)) {
            continue;
        }
        const UINT32 microcodeSize = amdMicrocodeGetSize(&ucodeHeader);
        if (microcodeSize < sizeof(AMD_MICROCODE_HEADER) || microcodeSize > dataSize - offset) {
            continue;
        }

        if (offset > paddingOffset) {
            UByteArray padding = body.mid(paddingOffset, offset - paddingOffset);
            addPadding(model, headerSize + paddingOffset, padding, index);
        }
        UModelIndex microcodeIndex;
        if (parseAmdMicrocodeHeader(body.mid(offset, microcodeSize), headerSize + offset, index, microcodeIndex)) {
            continue;
        }

        // Several patches can follow each other, keep scanning after this one
        status = U_SUCCESS;
        paddingOffset = offset + microcodeSize;
        offset = paddingOffset - 1;
    }

    // Padding after the last patch, only if any were found, so other images stay without children
    if (status == U_SUCCESS && paddingOffset < dataSize) {
        UByteArray padding = body.mid(paddingOffset);
        addPadding(model, headerSize + paddingOffset, padding, index);
    }

    return status;
}

USTATUS FfsParser::parseAmdMicrocodeHeader(const UByteArray & microcode, const UINT32 localOffset,
                                           const UModelIndex & parent, UModelIndex & index)
{
    // We have enough data to fit the header
    AMD_MICROCODE_HEADER ucodeHeader;
    if (!ByteReader(microcode).read(0, ucodeHeader)) {
        return U_INVALID_MICROCODE;
    }

    if (!amdMicrocodeHeaderValid(&ucodeHeader)) {
        return U_INVALID_MICROCODE;
    }

    // We have enough data to fit the whole TotalSize, and the microcode isn't smaller than its own header
    UINT32 microcodeSize = amdMicrocodeGetSize(&ucodeHeader);
    if (microcodeSize < sizeof(AMD_MICROCODE_HEADER) || (UINT32)microcode.size() < microcodeSize) {
        return U_INVALID_MICROCODE;
    }

    // Add info
    UString name("AMD microcode");
    UString info =
        usprintf("Date: %02X.%02X.%04x\nCPU signature: %08Xh\nRevision: %08Xh", amdMicrocodeGetDay(&ucodeHeader),
                 amdMicrocodeGetMonth(&ucodeHeader), amdMicrocodeGetYear(&ucodeHeader),
                 ucodeHeader.ProcessorSignature, ucodeHeader.UpdateRevision);

    // Add tree item
    index = model->addItem(localOffset, Types::AmdMicrocode, 0, name, UString(), info, UByteArray(),
                           microcode.left(microcodeSize), UByteArray(), Fixed, parent);

    // No need to parse the body further for now
    return U_SUCCESS;
}

UString FfsParser::getMeVersionFromPartition(const UByteArray & partition)
{
    // Search for new signature
    UINT32 mn2Sig = ME_VERSION_SIGNATURE2; // $MN2
    UByteArray sig2(reinterpret_cast<const char*>(&mn2Sig), sizeof(mn2Sig));
    INT32 vOff = (INT32)partition.indexOf(sig2);
    if (vOff < 0) { // No $MN2 in this partition
        // Search for old signature
        UINT32 manSig = ME_VERSION_SIGNATURE; // $MAN
        UByteArray sig(reinterpret_cast<const char*>(&manSig), sizeof(manSig));
        vOff = (INT32)partition.indexOf(sig);
        if (vOff < 0) { // No $MAN in this partition
            return UString("");
        }
    }

    ME_VERSION ver;
    if (!ByteReader(partition).read((UINT32)vOff, ver))
        return UString(""); // Not enough data
    return usprintf("%u.%u.%u.%u", ver.Major, ver.Minor, ver.Bugfix, ver.Build);
}

USTATUS FfsParser::parseBpdtRegion(const UByteArray & region, const UINT32 localOffset,
                                   const UINT32 sbpdtOffsetFixup, const UModelIndex & parent, UModelIndex & index,
                                   UString & meVersion, std::vector<SPLIT_PARTITION_INFO>* splitPartitions)
{
    UINT32 regionSize = (UINT32)region.size();

    // Populate partition table header
    const ByteReader reader(region);
    BPDT_HEADER ptHeader;
    if (!reader.read(0, ptHeader)) {
        msgError(BpdtMessages::TooSmallForHeader,
                 UString("BPDT region too small to fit BPDT partition table header"), parent);
        return U_INVALID_ME_PARTITION_TABLE;
    }

    // Check numEntries to be sane
    if (ptHeader.NumEntries >= 0x100) {
        msgError(BpdtMessages::TooManyEntries, UString("Too many BPDT partition table entries"), parent);
        return U_INVALID_ME_PARTITION_TABLE;
    }

    // Check region size again
    std::vector<BPDT_ENTRY> ptEntries;
    if (!reader.readArray(sizeof(BPDT_HEADER), ptHeader.NumEntries, ptEntries)) {
        msgError(BpdtMessages::TooSmallForTable, UString("BPDT region too small to fit BPDT partition table"),
                 parent);
        return U_INVALID_ME_PARTITION_TABLE;
    }
    UINT32 ptBodySize = ptHeader.NumEntries * sizeof(BPDT_ENTRY);
    UINT32 ptSize = sizeof(BPDT_HEADER) + ptBodySize;

    // Get info
    UByteArray header = region.left(sizeof(BPDT_HEADER));
    UByteArray body = region.mid(sizeof(BPDT_HEADER), ptBodySize);

    UString name = UString("BPDT partition table");
    UString info =
        usprintf("Number of entries: %u\nVersion: %02Xh\nRedundancy flag: %Xh\nChecksum: %08Xh",
                 ptHeader.NumEntries, ptHeader.HeaderVersion, ptHeader.RedundancyFlag, ptHeader.Checksum);
    // Version 2 headers keep a CRC32 of the header after the signature and of the entries, with the checksum
    // field zeroed. What version 1 headers keep there is not known, so only its value is shown
    if (ptHeader.HeaderVersion == BPDT_HEADER_VERSION_2) {
        const UINT32 coveredOffset = sizeof(ptHeader.Signature);
        UByteArray covered = region.mid(coveredOffset, ptSize - coveredOffset);
        memset(covered.data() + offsetof(BPDT_HEADER, Checksum) - coveredOffset, 0, sizeof(ptHeader.Checksum));
        const UINT32 calculated =
            (UINT32)crc32(0, reinterpret_cast<const UINT8*>(covered.constData()), (UINT32)covered.size());
        info += (calculated == ptHeader.Checksum) ? UString(", valid")
                                                  : usprintf(", invalid, should be %08Xh", calculated);
    }
    info += usprintf("\nIFWI version: %Xh\nFITC version: %u.%u.%u.%u", ptHeader.IfwiVersion, ptHeader.FitcMajor,
                     ptHeader.FitcMinor, ptHeader.FitcHotfix, ptHeader.FitcBuild);

    // Add tree item
    index = model->addItem(localOffset, Types::BpdtStore, 0, name, UString(), info, header, body, UByteArray(),
                           Fixed, parent);

    // Adjust offset
    UINT32 offset = sizeof(BPDT_HEADER);

    // Add partition table entries
    std::vector<BPDT_PARTITION_INFO> partitions;
    for (size_t i = 0; i < ptEntries.size(); i++) {
        // Populate entry header
        const BPDT_ENTRY & ptEntry = ptEntries[i];

        // Get info
        name = bpdtEntryTypeToUString(ptEntry.Type);
        info = usprintf("Type: %Xh\nPartition offset: %Xh\nPartition length: %Xh", ptEntry.Type, ptEntry.Offset,
                        ptEntry.Size)
            + UString("\nSplit sub-partition first part: ")
            + (ptEntry.SplitSubPartitionFirstPart ? "Yes" : "No")
            + UString("\nSplit sub-partition second part: ")
            + (ptEntry.SplitSubPartitionSecondPart ? "Yes" : "No")
            + UString("\nCode sub-partition: ")
            + (ptEntry.CodeSubPartition ? "Yes" : "No")
            + UString("\nUMA cacheable: ")
            + (ptEntry.UmaCacheable ? "Yes" : "No");

        // Add tree item
        UByteArray entry(reinterpret_cast<const char*>(&ptEntry), sizeof(BPDT_ENTRY));
        UModelIndex entryIndex = model->addItem(localOffset + offset, Types::BpdtEntry, 0, name, UString(), info,
                                                UByteArray(), entry, UByteArray(), Fixed, index);

        // Adjust offset
        offset += sizeof(BPDT_ENTRY);

        if (ptEntry.Offset != 0 && ptEntry.Offset != 0xFFFFFFFF && ptEntry.Size != 0) {
            // Add to partitions vector
            BPDT_PARTITION_INFO partition = { };
            partition.type = Types::BpdtPartition;
            partition.ptEntry = ptEntry;
            partition.ptEntry.Offset -= sbpdtOffsetFixup;
            partition.index = entryIndex;
            partitions.push_back(partition);
        }
    }

    // Sort partitions by offset, equal ones in table order, then keep the ones that fit into the region and don't
    // intersect the previous one, with paddings between them. A single pass keeps tables with many invalid
    // entries from taking quadratic time
    std::stable_sort(partitions.begin(), partitions.end());
    std::vector<BPDT_PARTITION_INFO> consistent;
    for (size_t i = 0; i < partitions.size(); i++) {
        BPDT_PARTITION_INFO & partition = partitions[i];

        // Check intersection with the partition table header
        if (partition.ptEntry.Offset < ptSize) {
            msgError(BpdtMessages::PartitionOverlapsTable,
                     UString("BPDT partition has intersection with BPDT partition table, skipped"),
                     partition.index);
            continue;
        }

        // Check that the partition is fully present in the image
        if ((UINT64)partition.ptEntry.Offset + (UINT64)partition.ptEntry.Size > regionSize) {
            if ((UINT64)partition.ptEntry.Offset >= (UINT64)region.size()) {
                msgError(BpdtMessages::PartitionOutsideImage,
                         UString("BPDT partition is located outside of the opened image, skipped"),
                         partition.index);
                continue;
            }
            msgError(BpdtMessages::PartitionTooBig, UString("BPDT partition can't fit into its region, truncated"),
                     partition.index);
            partition.ptEntry.Size = regionSize - (UINT32)partition.ptEntry.Offset;
        }

        // Check for intersection with the previous partition
        const UINT32 previousPartitionEnd =
            consistent.empty() ? ptSize : consistent.back().ptEntry.Offset + consistent.back().ptEntry.Size;
        if (partition.ptEntry.Offset < previousPartitionEnd) {
            // Check if the partition is located inside the previous one
            if (partition.ptEntry.Offset + partition.ptEntry.Size <= previousPartitionEnd) {
                msgWarning(BpdtMessages::PartitionInsideAnother,
                           UString("BPDT partition is located inside another BPDT partition, skipped"),
                           partition.index);
                continue;
            }
            else {
                msgError(BpdtMessages::PartitionsOverlap,
                         UString("BPDT partition intersects with previous one, skipped"), partition.index);
                continue;
            }
        }
        // Check for padding between the previous partition and this one
        else if (partition.ptEntry.Offset > previousPartitionEnd) {
            BPDT_PARTITION_INFO padding = { };
            padding.ptEntry.Offset = previousPartitionEnd;
            padding.ptEntry.Size = partition.ptEntry.Offset - previousPartitionEnd;
            padding.type = Types::Padding;
            consistent.push_back(padding);
        }
        consistent.push_back(partition);
    }
    partitions.swap(consistent);

    // Without any valid partition, the rest of the region after the partition table becomes a single padding
    BPDT_PARTITION_INFO padding = { };
    if (partitions.empty()) {
        padding.ptEntry.Offset = ptSize;
        padding.ptEntry.Size = ptSize < regionSize ? regionSize - ptSize : 0;
        padding.type = Types::Padding;
        partitions.push_back(padding);
    }
    // Check for padding after the last partition
    if ((UINT32)partitions.back().ptEntry.Offset + (UINT32)partitions.back().ptEntry.Size < regionSize) {
        padding.ptEntry.Offset = partitions.back().ptEntry.Offset + partitions.back().ptEntry.Size;
        padding.ptEntry.Size = regionSize - padding.ptEntry.Offset;
        padding.type = Types::Padding;
        partitions.push_back(padding);
    }

    // Partition map is consistent
    for (size_t i = 0; i < partitions.size(); i++) {
        if (partitions[i].type == Types::BpdtPartition) {
            // Get info
            UString name = bpdtEntryTypeToUString(partitions[i].ptEntry.Type);
            UByteArray partition = region.mid(partitions[i].ptEntry.Offset, partitions[i].ptEntry.Size);

            UString info = usprintf("Type: %Xh", partitions[i].ptEntry.Type)
                + UString("\nSplit sub-partition first part: ")
                + (partitions[i].ptEntry.SplitSubPartitionFirstPart ? "Yes" : "No")
                + UString("\nSplit sub-partition second part: ")
                + (partitions[i].ptEntry.SplitSubPartitionSecondPart ? "Yes" : "No")
                + UString("\nCode sub-partition: ")
                + (partitions[i].ptEntry.CodeSubPartition ? "Yes" : "No")
                + UString("\nUMA cacheable: ")
                + (partitions[i].ptEntry.UmaCacheable ? "Yes" : "No");

            UString text = name;

            // Add tree item
            UModelIndex partitionIndex =
                model->addItem(localOffset + partitions[i].ptEntry.Offset, Types::BpdtPartition, 0, name, text,
                               info, UByteArray(), partition, UByteArray(), Fixed, parent);

            // Populate ME version from FTPR partition
            if (partitions[i].ptEntry.Type == BPDT_ENTRY_TYPE_FTPR) {
                meVersion = getMeVersionFromPartition(partition);
            }

            // Special case of S-BPDT
            if (partitions[i].ptEntry.Type == BPDT_ENTRY_TYPE_S_BPDT && !nestedTooDeep(partitionIndex)) {
                UModelIndex sbpdtIndex;
                UString meVersion;
                // Third parameter is a fixup for S-BPDT offset entries, because they are calculated from the start
                // of BIOS region
                parseBpdtRegion(partition, 0, partitions[i].ptEntry.Offset, partitionIndex, sbpdtIndex, meVersion,
                                splitPartitions);
            }

            // Parse code partitions
            UINT32 partitionSignature = 0;
            (void)ByteReader(partition).read(0, partitionSignature);
            SPLIT_PARTITION_INFO splitPartition;
            splitPartition.type = partitions[i].ptEntry.Type;
            splitPartition.isFirst = partitions[i].ptEntry.SplitSubPartitionFirstPart != 0;
            splitPartition.index = partitionIndex;
            if (partitionSignature == CPD_SIGNATURE && splitPartition.isFirst && splitPartitions != NULL) {
                splitPartitions->push_back(splitPartition);
            }
            else if (partitionSignature == CPD_SIGNATURE) {
                // Parse code partition contents
                UModelIndex cpdIndex;
                parseCpdRegion(partition, 0, partitionIndex, cpdIndex);
            }
            // EFW and SOC ESE package partitions, and some of unknown type, hold a BPDT of their own with offsets
            // from their start
            else if (partitions[i].ptEntry.Type != BPDT_ENTRY_TYPE_S_BPDT
                     && (partitionSignature == BPDT_GREEN_SIGNATURE || partitionSignature == BPDT_YELLOW_SIGNATURE)
                     && !nestedTooDeep(partitionIndex)) {
                UModelIndex nestedIndex;
                UString nestedVersion;
                parseBpdtRegion(partition, 0, 0, partitionIndex, nestedIndex, nestedVersion, splitPartitions);
            }
            // The second part of a split sub-partition goes on where the first part, listed in another BPDT,
            // stops, so its modules can't be placed from here. Volumes in it, like the NVRAM of an OBB, are found
            else if (partitions[i].ptEntry.SplitSubPartitionSecondPart) {
                if (splitPartitions != NULL && !splitPartition.isFirst)
                    splitPartitions->push_back(splitPartition);
                else
                    (void)parseRawArea(partitionIndex);
            }

            // Known types have gaps between them, so the name table decides which ones are known
            if (name.startsWith("Unknown")) {
                msgWarning(BpdtMessages::EntryTypeUnknown, UString("BPDT entry of unknown type found"),
                           partitionIndex);
            }
        }
        else if (partitions[i].type == Types::Padding) {
            UByteArray padding = region.mid(partitions[i].ptEntry.Offset, partitions[i].ptEntry.Size);

            // Add tree item
            addPadding(model, localOffset + partitions[i].ptEntry.Offset, padding, parent);
        }
    }

    // Try getting ME version from RBEP partition if it's still not found
    if (meVersion.isEmpty()) {
        for (size_t i = 0; i < partitions.size(); i++) {
            if (partitions[i].type == Types::BpdtPartition) {
                // Populate ME version from RBEP partition
                if (partitions[i].ptEntry.Type == BPDT_ENTRY_TYPE_RBEP) {
                    UByteArray partition = region.mid(partitions[i].ptEntry.Offset, partitions[i].ptEntry.Size);
                    meVersion = getMeVersionFromPartition(partition);
                }
            }
        }
    }

    return U_SUCCESS;
}

// The two parts of a split partition belong together when the directory in the first one says so: its entries go
// past the first part and end where both do, up to the padding to a page. Their lengths are real, as none is
// Huffman compressed, and only code lies across the cut
static bool isSplitCpd(const UByteArray & bothParts, const UINT32 firstPartSize)
{
    const ByteReader reader(bothParts);
    CPD_REV1_HEADER header;
    std::vector<CPD_ENTRY> entries;
    if (!reader.read(0, header))
        return false;
    const UINT32 headerSize = header.HeaderVersion == 1 ? sizeof(CPD_REV1_HEADER) : sizeof(CPD_REV2_HEADER);
    if (headerSize + (UINT64)header.NumEntries * sizeof(CPD_ENTRY) > firstPartSize
        || !reader.readArray(headerSize, header.NumEntries, entries))
        return false;

    UINT64 end = 0;
    for (size_t i = 0; i < entries.size(); i++) {
        const UINT64 entryEnd = (UINT64)entries[i].Offset.Offset + entries[i].Length;
        UString name =
            uFromLatin1(reinterpret_cast<const char*>(entries[i].EntryName), sizeof(entries[i].EntryName));
        const bool isCut = entries[i].Offset.Offset < firstPartSize && entryEnd > firstPartSize;
        if (entries[i].Offset.HuffmanCompressed || (isCut && (name.endsWith(".man") || name.endsWith(".met"))))
            return false;
        end = std::max(end, entryEnd);
    }
    const UINT64 size = (UINT64)bothParts.size();
    return end > firstPartSize && end <= size && size - end < 0x1000;
}

// Joins the parts of each partition that is split over two boot partitions, once all of them are in the tree: the
// second part can come first in the image. Parts that don't make a whole are parsed on their own
void FfsParser::parseSplitPartitions(const std::vector<SPLIT_PARTITION_INFO> & parts)
{
    std::map<UINT32, std::vector<size_t>> partsByType;
    for (size_t i = 0; i < parts.size(); i++)
        partsByType[parts[i].type].push_back(i);

    for (size_t i = 0; i < parts.size(); i++) {
        const std::vector<size_t> & sameType = partsByType[parts[i].type];
        if (sameType.size() == 2 && parts[sameType[0]].isFirst != parts[sameType[1]].isFirst) {
            const bool inOrder = parts[sameType[0]].isFirst;
            const UModelIndex & first = parts[sameType[inOrder ? 0 : 1]].index;
            const UModelIndex & second = parts[sameType[inOrder ? 1 : 0]].index;
            const UByteArray bothParts = model->body(first) + model->body(second);
            const UINT32 firstPartSize = model->bodySize(first);
            if (isSplitCpd(bothParts, firstPartSize)) {
                if (i == sameType[0]) {
                    UModelIndex cpdIndex;
                    parseCpdRegion(bothParts, 0, first, cpdIndex, firstPartSize, second);
                }
                continue;
            }
        }
        if (parts[i].isFirst) {
            UModelIndex cpdIndex;
            parseCpdRegion(model->body(parts[i].index), 0, parts[i].index, cpdIndex);
        }
        else {
            (void)parseRawArea(parts[i].index);
        }
    }
}

USTATUS FfsParser::parseCpdFile(const UByteArray & file, const UINT32 localOffset, const UModelIndex & parent,
                                UModelIndex & index)
{
    // Only a table of a known version that fits in the file, as parseCpdRegion takes it, makes the file one
    const ByteReader reader(file);
    CPD_REV1_HEADER cpdHeader;
    if (!reader.read(0, cpdHeader) || cpdHeader.Signature != CPD_SIGNATURE)
        return U_INVALID_ME_PARTITION_TABLE;
    UINT32 ptHeaderSize = 0;
    if (cpdHeader.HeaderVersion == 1)
        ptHeaderSize = sizeof(CPD_REV1_HEADER);
    else if (cpdHeader.HeaderVersion == 2)
        ptHeaderSize = sizeof(CPD_REV2_HEADER);
    else
        return U_INVALID_ME_PARTITION_TABLE;
    if (!reader.fits(0, ptHeaderSize + (UINT64)cpdHeader.NumEntries * sizeof(CPD_ENTRY)))
        return U_INVALID_ME_PARTITION_TABLE;

    // The partition is named as its CPD, and the CPD's items go into it, as in a partition of a table
    const UString name = visibleAsciiOrHex(cpdHeader.ShortName, sizeof(cpdHeader.ShortName));
    index = model->addItem(localOffset, Types::MePartition, Subtypes::CodeFptPartition, name, UString(), UString(),
                           UByteArray(), file, UByteArray(), Fixed, parent);
    UModelIndex cpdIndex;
    return parseCpdRegion(file, 0, index, cpdIndex);
}

USTATUS FfsParser::parseCpdRegion(const UByteArray & region, const UINT32 localOffset, const UModelIndex & parent,
                                  UModelIndex & index, const UINT32 firstPartSize, const UModelIndex & secondPart)
{
    // Populate partition table header
    const ByteReader reader(region);
    CPD_REV1_HEADER cpdHeader;
    if (!reader.read(0, cpdHeader)) {
        msgError(CpdMessages::TooSmallForRev1Header, UString("CPD too small to fit rev1 partition table header"),
                 parent);
        return U_INVALID_ME_PARTITION_TABLE;
    }

    // Check header version to be known
    UINT32 ptHeaderSize = 0;
    if (cpdHeader.HeaderVersion == 2) {
        if (!reader.fits(0, sizeof(CPD_REV2_HEADER))) {
            msgError(CpdMessages::TooSmallForRev2Header,
                     UString("CPD too small to fit rev2 partition table header"), parent);
            return U_INVALID_ME_PARTITION_TABLE;
        }

        ptHeaderSize = sizeof(CPD_REV2_HEADER);
    }
    else if (cpdHeader.HeaderVersion == 1) {
        ptHeaderSize = sizeof(CPD_REV1_HEADER);
    }
    else {
        msgWarning(CpdMessages::HeaderVersionUnknown,
                   usprintf("Unknown CPD partition table header version %u", cpdHeader.HeaderVersion), parent);
        return U_INVALID_ME_PARTITION_TABLE;
    }

    // Check directory size again
    std::vector<CPD_ENTRY> cpdEntries;
    if (!reader.readArray(ptHeaderSize, cpdHeader.NumEntries, cpdEntries)) {
        msgError(CpdMessages::TooSmallForTable, UString("CPD too small to fit the whole partition table"), parent);
        return U_INVALID_ME_PARTITION_TABLE;
    }
    UINT32 ptBodySize = cpdHeader.NumEntries * sizeof(CPD_ENTRY);
    UINT32 ptSize = ptHeaderSize + ptBodySize;

    // Get info
    UByteArray header = region.left(ptHeaderSize);
    UByteArray body = region.mid(ptHeaderSize, ptBodySize);
    UString name = usprintf("CPD partition table");
    UString info = usprintf("Number of entries: %u\nHeader version: %u\nEntry version: %u", cpdHeader.NumEntries,
                            cpdHeader.HeaderVersion, cpdHeader.EntryVersion);

    // Add tree item
    index = model->addItem(localOffset, Types::CpdStore, 0, name, UString(), info, header, body, UByteArray(),
                           Fixed, parent);

    // Add partition table entries
    std::vector<CPD_PARTITION_INFO> partitions;
    UINT32 offset = ptHeaderSize;
    for (size_t i = 0; i < cpdEntries.size(); i++) {
        // Populate entry header
        const CPD_ENTRY & cpdEntry = cpdEntries[i];
        UByteArray entry(reinterpret_cast<const char*>(&cpdEntry), sizeof(CPD_ENTRY));

        // Get info
        name = uFromLatin1(reinterpret_cast<const char*>(cpdEntry.EntryName), sizeof(cpdEntry.EntryName));
        info = usprintf("Entry offset: %Xh\nEntry length: %Xh\nHuffman compressed: ", cpdEntry.Offset.Offset,
                        cpdEntry.Length)
            + (cpdEntry.Offset.HuffmanCompressed ? "Yes" : "No");

        // Add tree item
        UModelIndex entryIndex = model->addItem(offset, Types::CpdEntry, 0, name, UString(), info, UByteArray(),
                                                entry, UByteArray(), Fixed, index);

        // Adjust offset
        offset += sizeof(CPD_ENTRY);

        if (cpdEntry.Offset.Offset != 0 && cpdEntry.Length != 0) {
            // Add to partitions vector
            CPD_PARTITION_INFO partition;
            partition.type = Types::CpdPartition;
            partition.ptEntry = cpdEntry;
            partition.tableLength = cpdEntry.Length;
            partition.index = entryIndex;
            partition.hasMetaData = false;
            partitions.push_back(partition);
        }
    }

    // Add padding if there are no partitions to add
    if (partitions.size() == 0) {
        UByteArray partition = region.mid(ptSize);

        // Add tree item
        addPadding(model, localOffset + ptSize, partition, parent);

        return U_SUCCESS;
    }

    // Sort partitions by offset, equal ones in table order
    std::stable_sort(partitions.begin(), partitions.end());

    // The version in the manifest tells the codes of Huffman modules. The header stays zeroed without a manifest
    CPD_MANIFEST_HEADER manifest = { };
    if (uFromLatin1(reinterpret_cast<const char*>(partitions[0].ptEntry.EntryName),
                    sizeof(partitions[0].ptEntry.EntryName))
            .endsWith(".man"))
        (void)reader.read(partitions[0].ptEntry.Offset.Offset, manifest);

    // Because lengths for all Huffmann-compressed partitions mean nothing at all, we need to split all partitions into 2 classes:
    // 1. CPD manifest
    // 2. Metadata entries
    // Code partitions are looked up by name, the first one in offset order after the manifest wins
    std::map<UString, size_t> partitionsByName;
    for (size_t j = 1; j < partitions.size(); j++) {
        const UString partitionName = uFromLatin1(reinterpret_cast<const char*>(partitions[j].ptEntry.EntryName),
                                                  sizeof(partitions[j].ptEntry.EntryName));
        partitionsByName.insert(std::make_pair(partitionName, j));
    }
    UINT32 i = 1; // manifest is index 0, .met partitions start at index 1
    while (i < partitions.size()) {
        name = uFromLatin1(reinterpret_cast<const char*>(partitions[i].ptEntry.EntryName),
                           sizeof(partitions[i].ptEntry.EntryName));

        // Check if the current entry is metadata entry
        if (!name.endsWith(".met")) {
            // No need to parse further, all metadata partitions are parsed
            break;
        }

        // Parse into data block, find Module Attributes extension, and get compressed size from there
        UINT32 offset = 0;
        UINT32 length = 0xFFFFFFFF; // Special guardian value
        UByteArray attributes;

        if (region.size() <= partitions[i].ptEntry.Offset.Offset) {
            break;
        }

        UByteArray partition = region.mid(partitions[i].ptEntry.Offset.Offset, partitions[i].ptEntry.Length);
        const ByteReader partitionReader(partition);
        CPD_EXTENTION_HEADER extHeader;
        CPD_EXT_MODULE_ATTRIBUTES attrHeader;
        while (partitionReader.read(offset, extHeader)) {
            if (extHeader.Length && extHeader.Length <= ((UINT32)partition.size() - offset)) {
                if (extHeader.Type == CPD_EXT_TYPE_MODULE_ATTRIBUTES
                    && extHeader.Length >= sizeof(CPD_EXT_MODULE_ATTRIBUTES)
                    && partitionReader.read(offset, attrHeader)) {
                    length = attrHeader.CompressedSize;
                    attributes = partition.mid(offset, extHeader.Length);
                }
                offset += extHeader.Length;
            }
            else
                break;
        }

        // Find the corresponding code partition by its name without the .met suffix
        name.chop(4);
        std::map<UString, size_t>::const_iterator found = partitionsByName.find(name);
        if (found != partitionsByName.end()) {
            const size_t j = found->second;
            // Found it, update its Length if needed
            if (partitions[j].ptEntry.Offset.HuffmanCompressed) {
                partitions[j].ptEntry.Length = length;
            }
            else if (length != 0xFFFFFFFF && partitions[j].ptEntry.Length != length) {
                msgError(CpdMessages::SizeDiffersFromMetadata,
                         usprintf("Partition size mismatch between partition table (%Xh) and partition metadata "
                                  "(%Xh)",
                                  partitions[j].ptEntry.Length, length),
                         partitions[j].index);
                partitions[j].ptEntry.Length = length; // Believe metadata
            }
            partitions[j].hasMetaData = true;
            partitions[j].attributes = attributes;
        }
        else {
            msgWarning(CpdMessages::MetadataWithoutCode, UString("CPD metadata without a code partition"),
                       partitions[i].index);
        }

        // Check the next partition
        i++;
    }

    // Sort partitions by offset, equal ones in table order, then keep the ones that fit into the region and don't
    // intersect the previous one, with paddings between them. A single pass keeps tables with many invalid
    // entries from taking quadratic time
    std::stable_sort(partitions.begin(), partitions.end());
    std::vector<CPD_PARTITION_INFO> consistent;
    for (size_t i = 0; i < partitions.size(); i++) {
        CPD_PARTITION_INFO & partition = partitions[i];

        // Check intersection with the partition table header
        if (partition.ptEntry.Offset.Offset < ptSize) {
            msgError(CpdMessages::PartitionOverlapsTable,
                     UString("CPD partition has intersection with CPD partition table, skipped"), partition.index);
            continue;
        }

        // Check that the partition is fully present in the image
        if ((UINT64)partition.ptEntry.Offset.Offset + (UINT64)partition.ptEntry.Length > (UINT64)region.size()) {
            if ((UINT64)partition.ptEntry.Offset.Offset >= (UINT64)region.size()) {
                msgError(CpdMessages::PartitionOutsideImage,
                         UString("CPD partition is located outside of the opened image, skipped"),
                         partition.index);
                continue;
            }
            if (!partition.hasMetaData && partition.ptEntry.Offset.HuffmanCompressed) {
                msgError(CpdMessages::CompressedWithoutMetadata,
                         UString("CPD partition is compressed but doesn't have metadata and can't fit into its "
                                 "region, length adjusted"),
                         partition.index);
            }
            else {
                msgError(CpdMessages::PartitionTooBig,
                         UString("CPD partition can't fit into its region, truncated"), partition.index);
            }
            partition.ptEntry.Length = (UINT32)region.size() - (UINT32)partition.ptEntry.Offset.Offset;
        }

        // Check for intersection with the previous partition
        const UINT32 previousPartitionEnd = consistent.empty()
            ? ptSize
            : consistent.back().ptEntry.Offset.Offset + consistent.back().ptEntry.Length;
        if (partition.ptEntry.Offset.Offset < previousPartitionEnd) {
            // A compressed partition without metadata has no real length, it ends where this one starts. Every
            // such partition does, so this is no news worth a message
            CPD_PARTITION_INFO & previous = consistent.back();
            if (!previous.hasMetaData && previous.ptEntry.Offset.HuffmanCompressed) {
                previous.ptEntry.Length =
                    (UINT32)partition.ptEntry.Offset.Offset - (UINT32)previous.ptEntry.Offset.Offset;
            }
            // Check if the partition is located inside the previous one
            else if (partition.ptEntry.Offset.Offset + partition.ptEntry.Length <= previousPartitionEnd) {
                // An entry for the very same bytes is a second name for them, which the table shows
                if (partition.ptEntry.Offset.Offset != previous.ptEntry.Offset.Offset
                    || partition.ptEntry.Length != previous.ptEntry.Length)
                    msgWarning(CpdMessages::PartitionInsideAnother,
                               UString("CPD partition is located inside another CPD partition, skipped"),
                               partition.index);
                continue;
            }
            else {
                msgError(CpdMessages::PartitionsOverlap,
                         UString("CPD partition intersects with previous one, skipped"), partition.index);
                continue;
            }
        }
        // Check for padding between the previous partition and this one
        else if (partition.ptEntry.Offset.Offset > previousPartitionEnd) {
            CPD_PARTITION_INFO padding = { };
            padding.ptEntry.Offset.Offset = previousPartitionEnd;
            padding.ptEntry.Length = partition.ptEntry.Offset.Offset - previousPartitionEnd;
            padding.type = Types::Padding;
            consistent.push_back(padding);
        }
        consistent.push_back(partition);
    }
    partitions.swap(consistent);

    // Without any valid partition, the rest of the region after the partition table becomes a single padding
    CPD_PARTITION_INFO padding = { };
    if (partitions.empty()) {
        padding.ptEntry.Offset.Offset = ptSize;
        padding.ptEntry.Length = ptSize < (UINT32)region.size() ? (UINT32)region.size() - ptSize : 0;
        padding.type = Types::Padding;
        partitions.push_back(padding);
    }
    // Check for padding after the last partition
    if ((UINT64)partitions.back().ptEntry.Offset.Offset + (UINT64)partitions.back().ptEntry.Length
        < (UINT64)region.size()) {
        padding.ptEntry.Offset.Offset = partitions.back().ptEntry.Offset.Offset + partitions.back().ptEntry.Length;
        padding.ptEntry.Length = (UINT32)region.size() - padding.ptEntry.Offset.Offset;
        padding.type = Types::Padding;
        partitions.push_back(padding);
    }

    // A padding across the cut of a split partition becomes one in each part
    for (size_t i = 0; i < partitions.size(); i++) {
        const UINT32 start = partitions[i].ptEntry.Offset.Offset;
        const UINT32 length = partitions[i].ptEntry.Length;
        if (partitions[i].type == Types::Padding
            && start < firstPartSize
            && (UINT64)start + length > firstPartSize) {
            partitions[i].ptEntry.Length = firstPartSize - start;
            padding.ptEntry.Offset.Offset = firstPartSize;
            padding.ptEntry.Length = length - partitions[i].ptEntry.Length;
            padding.type = Types::Padding;
            partitions.insert(partitions.begin() + i + 1, padding);
            break;
        }
    }

    // Partition map is consistent
    for (size_t i = 0; i < partitions.size(); i++) {
        // The items behind the cut of a split partition go into its second part
        const UINT32 start = partitions[i].ptEntry.Offset.Offset;
        const bool inSecondPart = start >= firstPartSize;
        const UModelIndex & partParent = inSecondPart ? secondPart : parent;
        const UINT32 partOffset = inSecondPart ? start - firstPartSize : localOffset + start;
        if (partitions[i].type == Types::CpdPartition) {
            UByteArray partition = region.mid(partitions[i].ptEntry.Offset.Offset, partitions[i].ptEntry.Length);

            // Get info
            name = uFromLatin1(reinterpret_cast<const char*>(partitions[i].ptEntry.EntryName),
                               sizeof(partitions[i].ptEntry.EntryName));

            // It's a manifest
            if (name.endsWith(".man")) {
                bool manifestParsed = false;
                CPD_MANIFEST_HEADER manifestHeader;
                if (!partitions[i].ptEntry.Offset.HuffmanCompressed
                    && ByteReader(partition).read(0, manifestHeader)) {
                    // The header length check is done in 64 bits, as it can overflow a 32-bit size_t
                    if (manifestHeader.HeaderId == ME_MANIFEST_HEADER_ID
                        && (UINT64)manifestHeader.HeaderLength * sizeof(UINT32) <= (UINT64)partition.size()) {
                        UByteArray header = partition.left(manifestHeader.HeaderLength * sizeof(UINT32));
                        UByteArray body = partition.mid(manifestHeader.HeaderLength * sizeof(UINT32));

                        // Add tree item
                        UModelIndex partitionIndex =
                            addMeManifest(partOffset, Types::CpdPartition, Subtypes::ManifestCpdPartition, name,
                                          header, body, partParent);

                        // Parse data as extensions area
                        // Add the header size as a local offset
                        // Since the body starts after the header length
                        parseCpdExtensionsArea(partitionIndex, (UINT32)header.size());
                        manifestParsed = true;
                    }
                }
                // A manifest that can't be parsed still needs its bytes in the tree
                if (!manifestParsed) {
                    info = UString("Huffman compressed: ")
                        + (partitions[i].ptEntry.Offset.HuffmanCompressed ? "Yes" : "No");
                    UModelIndex partitionIndex =
                        model->addItem(partOffset, Types::CpdPartition, Subtypes::ManifestCpdPartition, name,
                                       UString(), info, UByteArray(), partition, UByteArray(), Fixed, partParent);
                    msgError(CpdMessages::ManifestUnreadable,
                             UString("CPD manifest partition is compressed or has an invalid header, not parsed"),
                             partitionIndex);
                }
            }
            // It's a metadata
            else if (name.endsWith(".met")) {
                info = UString("Huffman compressed: ")
                    + (partitions[i].ptEntry.Offset.HuffmanCompressed ? "Yes" : "No");

                // Calculate SHA256 hash over the metadata and add it to its info
                UByteArray hash(SHA256_HASH_SIZE, '\x00');
                sha256(partition.constData(), partition.size(), hash.data());
                info += UString("\nMetadata hash: ") + UString(hash.toHex().constData());

                // Add three item
                UModelIndex partitionIndex =
                    model->addItem(partOffset, Types::CpdPartition, Subtypes::MetadataCpdPartition, name,
                                   UString(), info, UByteArray(), partition, UByteArray(), Fixed, partParent);

                // Parse data as extensions area
                parseCpdExtensionsArea(partitionIndex, 0);
            }
            // It's a code
            else {
                info = UString("Huffman compressed: ")
                    + (partitions[i].ptEntry.Offset.HuffmanCompressed ? "Yes" : "No");

                // Calculate SHA256 hash over the code and add it to its info
                UByteArray hash(SHA256_HASH_SIZE, '\x00');
                sha256(partition.constData(), partition.size(), hash.data());
                info += UString("\nHash: ") + UString(hash.toHex().constData());

                // Key files, such as oem.key, are a manifest with a key manifest extension
                const UString leakedKey = leakedKeyLookup(cpdManifestPublicKeyPem(partition));
                if (!leakedKey.isEmpty())
                    info += UString("\nSigning key is leaked: ") + leakedKey;

                // An entry across the cut of a split partition has its bytes up to there as body
                const bool isCut = !inSecondPart && (UINT64)start + partitions[i].ptEntry.Length > firstPartSize;
                const UByteArray body = isCut ? partition.left(firstPartSize - start) : partition;
                UModelIndex codeIndex =
                    model->addItem(partOffset, Types::CpdPartition, Subtypes::CodeCpdPartition, name, UString(),
                                   info, UByteArray(), body, UByteArray(), Fixed, partParent);
                if (isCut)
                    addSplitItemRest(codeIndex, partition, secondPart);
                if (!leakedKey.isEmpty()) {
                    msgWarning(CpdMessages::ManifestKeyLeaked,
                               UString("CPD manifest is signed with a leaked key (")
                                   + leakedKey
                                   + UString("), anyone can sign a modified one"),
                               codeIndex);
                }

                // Some modules, like the oem.key of a Bring Up partition, are a CPD of their own with its manifest
                UINT32 codeSignature = 0;
                if (ByteReader(partition).read(0, codeSignature) && codeSignature == CPD_SIGNATURE) {
                    if (!nestedTooDeep(codeIndex)) {
                        UModelIndex nestedIndex;
                        parseCpdRegion(partition, 0, codeIndex, nestedIndex);
                    }
                }
                else if (isCut || !unpackCpdModule(codeIndex, partitions[i], manifest)) {
                    (void)parseRawArea(codeIndex);
                }
            }
        }
        else if (partitions[i].type == Types::Padding) {
            UByteArray partition = region.mid(partitions[i].ptEntry.Offset.Offset, partitions[i].ptEntry.Length);

            // Add tree item
            addPadding(model, partOffset, partition, partParent);
        }
        else {
            msgWarning(CpdMessages::PartitionTypeUnknown, UString("CPD partition of unknown type found"), parent);
            return U_INVALID_ME_PARTITION_TABLE;
        }
    }

    return U_SUCCESS;
}

// Adds the item of a manifest, whose header ends with its key and signature, and reports a leaked key
UModelIndex FfsParser::addMeManifest(const UINT32 offset, const UINT8 type, const UINT8 subtype,
                                     const UString & name, const UByteArray & header, const UByteArray & body,
                                     const UModelIndex & parent)
{
    CPD_MANIFEST_HEADER manifestHeader = { };
    (void)ByteReader(header).read(0, manifestHeader);
    const UINT32 headerLength = manifestHeader.HeaderLength * (UINT32)sizeof(UINT32);
    const UINT32 manifestSize = manifestHeader.Size * (UINT32)sizeof(UINT32);
    const UINT32 modulusSize = manifestHeader.ModulusSize * (UINT32)sizeof(UINT32);
    const UINT32 exponentSize = manifestHeader.ExponentSize * (UINT32)sizeof(UINT32);
    UString info = usprintf("Header type: %u\nHeader length: %Xh (%u)\nHeader version: %Xh\n"
                            "Flags: %08Xh\nVendor: %Xh\nDate: %Xh\nSize: %Xh (%u)\n"
                            "Version: %u.%u.%u.%u\nSecurity version number: %u\n"
                            "Modulus size: %Xh (%u)\nExponent size: %Xh (%u)",
                            manifestHeader.HeaderType, headerLength, headerLength, manifestHeader.HeaderVersion,
                            manifestHeader.Flags, manifestHeader.Vendor, manifestHeader.Date, manifestSize,
                            manifestSize, manifestHeader.VersionMajor, manifestHeader.VersionMinor,
                            manifestHeader.VersionBugfix, manifestHeader.VersionBuild,
                            manifestHeader.SecurityVersion, modulusSize, modulusSize, exponentSize, exponentSize);
    const UString leakedKey = leakedKeyLookup(cpdManifestPublicKeyPem(header));
    if (!leakedKey.isEmpty())
        info += UString("\nSigning key is leaked: ") + leakedKey;

    const UModelIndex index =
        model->addItem(offset, type, subtype, name, UString(), info, header, body, UByteArray(), Fixed, parent);
    if (!leakedKey.isEmpty()) {
        msgWarning(MeMessages::ManifestKeyLeaked,
                   UString("Manifest is signed with a leaked key (")
                       + leakedKey
                       + UString("), anyone can sign a modified one"),
                   index);
    }
    return index;
}

// Gives the item of the entry that a split partition is cut in the whole of its data, and adds an item for the
// rest to the second part. The whole is shown once, below the item that has its start
void FfsParser::addSplitItemRest(const UModelIndex & index, const UByteArray & whole,
                                 const UModelIndex & secondPart)
{
    const UINT32 firstSize = model->bodySize(index);
    const UINT32 restSize = (UINT32)whole.size() - firstSize;
    const UINT32 itemBase = model->base(index);
    const UINT32 restBase = model->base(secondPart) + model->headerSize(secondPart);
    const UString info =
        usprintf("Whole size: %Xh (%u)\nSplit: %Xh bytes at base %Xh, %Xh bytes at base %Xh", (UINT32)whole.size(),
                 (UINT32)whole.size(), firstSize, itemBase, restSize, restBase);

    model->addInfo(index, UString("\n") + info);
    model->setUncompressedData(index, whole);
    SPLIT_ITEM_RECORD splitRecord = { };
    splitRecord.firstSize = firstSize;
    splitRecord.restBase = restBase;
    model->addRecord(index, splitRecord);
    msgInfo(CpdMessages::PartitionSplit,
            usprintf("Partition is split over two boot partitions, %Xh of its %Xh bytes are in the second part at "
                     "base %Xh. Its whole contents are shown here",
                     restSize, (UINT32)whole.size(), restBase),
            index);

    const UModelIndex restIndex = model->addItem(
        model->headerSize(secondPart), Types::CpdPartition, Subtypes::CodeCpdPartition, model->name(index),
        UString(), info + usprintf("\nThe whole contents are shown at base %Xh", itemBase), UByteArray(),
        whole.mid((int)firstSize), UByteArray(), Fixed, secondPart);
    SPLIT_ITEM_REST_RECORD restRecord = { };
    restRecord.itemBase = itemBase;
    model->addRecord(restIndex, restRecord);
}

// Adds the unpacked data of a compressed module to its item, and checks the image hash its metadata holds. Huffman
// modules of newer partitions have no metadata. Returns false for a module left as it is, such as an encrypted one
bool FfsParser::unpackCpdModule(const UModelIndex & index, const CPD_PARTITION_INFO & partition,
                                const CPD_MANIFEST_HEADER & manifest)
{
    const UByteArray module = model->body(index);
    CPD_EXT_MODULE_ATTRIBUTES attributes = { };
    if (!ByteReader(partition.attributes).read(0, attributes) && partition.ptEntry.Offset.HuffmanCompressed) {
        attributes.CompressionType = CPD_EXT_MODULE_COMPRESSION_TYPE_HUFFMAN;
        attributes.UncompressedSize = partition.tableLength;
    }
    if (attributes.Encryption != 0 || isUniformByte(module, 0xFF)) // Encrypted or erased
        return false;

    UString info;
    UByteArray unpacked;
    USTATUS result = U_SUCCESS;
    if (attributes.CompressionType == CPD_EXT_MODULE_COMPRESSION_TYPE_LZMA) {
        UINT32 dictionarySize = 0;
        result = cseLzmaDecompress(module, dictionarySize, unpacked);
        info = UString("\nCompression algorithm: ")
            + compressionTypeToUString(COMPRESSION_ALGORITHM_LZMA)
            + usprintf("\nLZMA dictionary size: %Xh", dictionarySize);
    }
    else if (attributes.CompressionType == CPD_EXT_MODULE_COMPRESSION_TYPE_HUFFMAN
             && manifest.HeaderId == ME_MANIFEST_HEADER_ID) {
        // ME 11, SPS 4 and ME 14.5 use one set of codes, all other versions the one that came with ME 12
        const bool me11Codes = manifest.VersionMajor == 11
            || manifest.VersionMajor == 4
            || (manifest.VersionMajor == 14 && manifest.VersionMinor == 5);
        result = cseHuffmanDecompress(module, attributes.UncompressedSize, me11Codes, unpacked);
        info = UString("\nCompression algorithm: Huffman");
    }
    else {
        return false;
    }
    if (result) {
        msgError(CpdMessages::ModuleUnpackFailed,
                 UString("Decompression failed with error ") + errorCodeToUString(result), index);
        return false;
    }
    if (unpacked.isEmpty()) {
        msgError(CpdMessages::ModuleDataEmpty, UString("Decompressed data is empty"), index);
        return false;
    }
    const UINT32 unpackedSize = (UINT32)unpacked.size();
    if (attributes.UncompressedSize != unpackedSize) {
        msgError(CpdMessages::ModuleSizeDiffers,
                 usprintf("Decompressed size stored in metadata %Xh (%u) differs from actual %Xh (%u)",
                          attributes.UncompressedSize, attributes.UncompressedSize, unpackedSize, unpackedSize),
                 index);
    }

    UByteArray stored = partition.attributes.mid(CpdExtModuleImageHashOffset);
    std::reverse(stored.begin(), stored.end());
    model->addInfo(index, info);
    addUnpackedMeModule(index, unpacked, stored);
    return true;
}

// Adds the unpacked data of a module to its item, and checks the image hash, given in hash order. It covers the
// packed or the unpacked data, and no field tells which. Returns false when it matches neither
bool FfsParser::addUnpackedMeModule(const UModelIndex & index, const UByteArray & unpacked,
                                    const UByteArray & hash)
{
    bool valid = true;
    model->addInfo(index,
                   usprintf("\nUncompressed size: %Xh (%u)", (UINT32)unpacked.size(), (UINT32)unpacked.size()));
    if (hash.size() == SHA256_HASH_SIZE || hash.size() == SHA384_HASH_SIZE) {
        const UByteArray module = model->body(index);
        UByteArray packedHash(hash.size(), '\x00');
        UByteArray unpackedHash(hash.size(), '\x00');
        if (hash.size() == SHA256_HASH_SIZE) {
            sha256(module.constData(), module.size(), packedHash.data());
            sha256(unpacked.constData(), unpacked.size(), unpackedHash.data());
        }
        else {
            sha384(module.constData(), module.size(), packedHash.data());
            sha384(unpacked.constData(), unpacked.size(), unpackedHash.data());
        }
        UString info = UString("\nImage hash: ") + UString(hash.toHex().constData());
        if (hash == unpackedHash) {
            info += UString(", valid for the uncompressed data");
        }
        else if (hash == packedHash) {
            info += UString(", valid for the compressed data");
        }
        else {
            valid = false;
            info += UString(", invalid, should be ")
                + UString(unpackedHash.toHex().constData())
                + UString(" for the uncompressed or ")
                + UString(packedHash.toHex().constData())
                + UString(" for the compressed data");
            msgError(CpdMessages::ModuleHashInvalid,
                     UString("Module matches its image hash neither compressed nor uncompressed"), index);
        }
        model->addInfo(index, info);
    }

    model->setUncompressedData(index, unpacked);
    model->setCompressed(index, true);
    return valid;
}

// Lists the names of the bits set in a flags value, names[0] for bit 0; bits without a name are left out
static UString flagNamesToUstring(const UINT32 value, const char* const names[], const UINT32 count)
{
    UString result;
    for (UINT32 bit = 0; bit < count; bit++) {
        if ((value & (1U << bit)) && names[bit][0] != '\0') {
            if (!result.isEmpty()) {
                result += UString(", ");
            }
            result += UString(names[bit]);
        }
    }
    return result.isEmpty() ? UString() : UString(" (") + result + UString(")");
}

// Key manifests and signed package infos share a 128-bit usage bitmap, one bit per kind of manifest
static UString cpdUsagesToUstring(const UINT8* bitmap)
{
    static const struct {
        UINT8 bit;
        const char* name;
    } usages[] = {
        { 0, "CSE BUP" },
        { 1, "CSE main" },
        { 2, "PMC" },
        { 3, "CSE RBE" },
        { 4, "IA microcode" },
        { 5, "ROT key manifest" },
        { 6, "TCSS IOM" },
        { 7, "TCSS MG" },
        { 8, "TCSS TBT" },
        { 9, "WCOD" },
        { 10, "LOCL" },
        { 11, "Intel UTOK" },
        { 13, "SPHY" },
        { 14, "ICC" },
        { 15, "IDLM" },
        { 16, "ISI" },
        { 17, "SAMF" },
        { 18, "PPHY" },
        { 19, "GBST" },
        { 32, "OEM boot policy" },
        { 33, "OEM iUnit bootloader" },
        { 34, "OEM iUnit main" },
        { 35, "OEM cAVS image 0" },
        { 36, "OEM cAVS image 1" },
        { 37, "OEM IFWI" },
        { 38, "OEM OS bootloader" },
        { 39, "OEM OS kernel" },
        { 40, "OEM SMIP" },
        { 41, "OEM ISH" },
        { 42, "OEM ISH 2" },
        { 43, "OEM debug" },
        { 44, "OEM lifecycle" },
        { 45, "OEM key manifest" },
        { 47, "OEM attestation key" },
        { 49, "OEM cosign RBE" },
        { 50, "OEM cosign IDLM" },
        { 51, "OEM cosign BUP" },
        { 52, "OEM cosign PMC" },
        { 53, "OEM DnX IFWI" },
        { 54, "OEM Boot Guard key manifest" },
        { 55, "OEM FIT patch" },
        { 56, "OEM ACM" },
        { 57, "OEM FDV" },
        { 58, "OEM ISI" },
        { 96, "HBMI" },
        { 97, "OMSM" },
        { 98, "GTGP" },
        { 99, "MDFI" },
        { 100, "PCOD" },
        { 101, "PHYP" },
        { 102, "Type-C controller" },
        { 103, "option ROM" },
    };
    UString result;
    for (size_t i = 0; i < sizeof(usages) / sizeof(usages[0]); i++) {
        if (bitmap[usages[i].bit / 8] & (1U << (usages[i].bit % 8))) {
            if (!result.isEmpty()) {
                result += UString(", ");
            }
            result += UString(usages[i].name);
        }
    }
    return result;
}

// The CSE stores the hashes it computes over data byte-reversed, and key and boot hashes as they are
static UString cpdHashToUstring(const UByteArray & data, const UINT32 offset, const UINT32 size,
                                const bool reversed)
{
    UByteArray hash = data.mid(offset, size);
    if (reversed) {
        std::reverse(hash.begin(), hash.end());
    }
    return UString(hash.toHex().constData());
}

static UString cpdNameToUstring(const UINT8* name, const size_t size)
{
    return uFromLatin1(reinterpret_cast<const char*>(name), size);
}

// Returns the info of an extension's own fields, each line starting with a line break. Sets headerSize to the
// size of its fixed part when entries follow it, and leaves it zero otherwise. Warning gets a message to show.
static UString cpdExtensionInfo(const UINT32 type, const bool inMetadata, const UByteArray & extension,
                                UINT32 & headerSize, UString & warning)
{
    static const char* const processFlags[] = { "fault tolerant",        "permanent",
                                                "single instance",       "trusted send/receive sender",
                                                "trusted notify sender", "public send/receive receiver",
                                                "public notify receiver" };
    static const char* const skuCapabilities[] = { "full manageability",
                                                   "standard manageability",
                                                   "AMT",
                                                   "",
                                                   "Intel Touch",
                                                   "",
                                                   "Soft Creek",
                                                   "Outside In",
                                                   "H",
                                                   "LP",
                                                   "ISH",
                                                   "",
                                                   "PAVP",
                                                   "reduced crypto",
                                                   "RCA",
                                                   "PRTCM",
                                                   "HAP platform",
                                                   "IPv6",
                                                   "KVM",
                                                   "",
                                                   "DAL",
                                                   "TLS",
                                                   "CILA",
                                                   "WLAN",
                                                   "wireless display",
                                                   "",
                                                   "NAP",
                                                   "alarm clock",
                                                   "Secure Boot",
                                                   "PTT",
                                                   "DNS proxy",
                                                   "" };
    const ByteReader reader(extension);
    const UINT32 length = (UINT32)extension.size();
    UString info;
    headerSize = 0;
    switch (type) {
        case CPD_EXT_TYPE_SYSTEM_INFO: {
            // The default configuration hash is 32 or 48 bytes, so the fixed part is 64 or 80 bytes, and entries
            // are 12 bytes: the two leave different remainders of 12
            const UINT32 hashSize =
                (length % sizeof(CPD_EXT_SYSTEM_INFO_ENTRY) == 8) ? SHA384_HASH_SIZE : SHA256_HASH_SIZE;
            UINT32 umaSize = 0, chipsetVersion = 0, pageableUmaSize = 0;
            if (length >= 32 + hashSize
                && reader.read(8, umaSize)
                && reader.read(12, chipsetVersion)
                && reader.read(16 + hashSize, pageableUmaSize)) {
                info += usprintf("\nUMA size: %Xh (%u)\nChipset version: %Xh", umaSize, umaSize, chipsetVersion);
                info += UString("\nImage default files hash: ") + cpdHashToUstring(extension, 16, hashSize, true);
                info += usprintf("\nPageable UMA size: %Xh (%u)", pageableUmaSize, pageableUmaSize);
                headerSize = 32 + hashSize;
            }
            break;
        }
        case CPD_EXT_TYPE_INIT_SCRIPT: {
            CPD_EXT_INIT_SCRIPT header;
            if (reader.read(0, header)) {
                info += usprintf("\nEntries: %u", header.EntryCount);
                headerSize = sizeof(header);
            }
            break;
        }
        case CPD_EXT_TYPE_FEATURE_PERMISSIONS: {
            CPD_EXT_FEATURE_PERMISSIONS header;
            if (reader.read(0, header)) {
                info += usprintf("\nEntries: %u", header.EntryCount);
                headerSize = sizeof(header);
            }
            break;
        }
        case CPD_EXT_TYPE_PARTITION_INFO: {
            CPD_EXT_PARTITION_INFO header;
            if (reader.read(0, header)) {
                info += UString("\nPartition name: ")
                    + cpdNameToUstring(header.PartitionName, sizeof(header.PartitionName));
                info += usprintf("\nPartition length: %Xh", header.PartitionLength);
                info += UString("\nPartition hash: ")
                    + cpdHashToUstring(extension, offsetof(CPD_EXT_PARTITION_INFO, PartitionHash),
                                       sizeof(header.PartitionHash), true);
                info += usprintf(
                    "\nVersion control number: %Xh\nPartition version major: %Xh\nPartition version minor: "
                    "%Xh\nData format version: %Xh\nInstance ID: %Xh\nFlags: %08Xh",
                    header.Vcn, header.PartitionVersionMajor, header.PartitionVersionMinor,
                    header.DataFormatVersion, header.InstanceId, header.Flags);
                headerSize = sizeof(header);
            }
            break;
        }
        case CPD_EXT_TYPE_SHARED_LIB_ATTRIBUTES: {
            CPD_EXT_SHARED_LIB_ATTRIBUTES attributes;
            if (reader.read(0, attributes)) {
                info += usprintf(
                    "\nContext size: %Xh (%u)\nTotal allocated virtual space: %Xh (%u)\nCode base address: "
                    "%Xh\nTLS size: %Xh (%u)",
                    attributes.ContextSize, attributes.ContextSize, attributes.TotalAllocVirtualSpace,
                    attributes.TotalAllocVirtualSpace, attributes.CodeBaseAddress, attributes.TlsSize,
                    attributes.TlsSize);
            }
            break;
        }
        case CPD_EXT_TYPE_PROCESS_ATTRIBUTES: {
            CPD_EXT_PROCESS_ATTRIBUTES attributes;
            if (reader.read(0, attributes)) {
                info += usprintf("\nFlags: %08Xh", attributes.Flags)
                    + flagNamesToUstring(attributes.Flags, processFlags,
                                         sizeof(processFlags) / sizeof(processFlags[0]));
                info +=
                    usprintf("\nMain thread ID: %Xh\nCode base address: %Xh\nUncompressed code size: %Xh (%u)\n"
                             "CM0 heap size: %Xh (%u)\nBSS size: %Xh (%u)\nDefault heap size: %Xh (%u)\n"
                             "Main thread entry: %Xh\nAllowed system calls: %08X%08X%08Xh\nUser ID: %Xh",
                             attributes.MainThreadId, attributes.CodeBaseAddress, attributes.UncompressedCodeSize,
                             attributes.UncompressedCodeSize, attributes.Cm0HeapSize, attributes.Cm0HeapSize,
                             attributes.BssSize, attributes.BssSize, attributes.DefaultHeapSize,
                             attributes.DefaultHeapSize, attributes.MainThreadEntry, attributes.AllowedSysCalls[2],
                             attributes.AllowedSysCalls[1], attributes.AllowedSysCalls[0], attributes.UserId);
                // Group IDs follow
                headerSize = sizeof(attributes);
            }
            break;
        }
        case CPD_EXT_TYPE_THREAD_ATTRIBUTES:
        case CPD_EXT_TYPE_DEVICE_TYPE:
        case CPD_EXT_TYPE_MMIO_RANGE:
        case CPD_EXT_TYPE_LOCKED_RANGES:
        case CPD_EXT_TYPE_USER_INFO:
        case CPD_EXT_TYPE_TARGET_PLATFORM_LIST:
            // Nothing but entries after the type and length
            if (length >= sizeof(CPD_EXTENTION_HEADER)) {
                headerSize = sizeof(CPD_EXTENTION_HEADER);
            }
            break;
        case CPD_EXT_TYPE_SPEC_FILE_PRODUCER: {
            CPD_EXT_SPEC_FILE_PRODUCER header;
            if (reader.read(0, header)) {
                info += usprintf("\nMajor number: %Xh\nFlags: %04Xh", header.MajorNumber, header.Flags);
                headerSize = sizeof(header);
            }
            break;
        }
        case CPD_EXT_TYPE_MODULE_ATTRIBUTES: {
            CPD_EXT_MODULE_ATTRIBUTES attributes;
            if (reader.read(0, attributes)) {
                info += usprintf("\nCompression type: %Xh\nEncryption: %Xh", attributes.CompressionType,
                                 attributes.Encryption);
                info += usprintf("\nUncompressed size: %Xh (%u)\nCompressed size: %Xh (%u)\n"
                                 "Global module ID: %Xh\nImage hash: ",
                                 attributes.UncompressedSize, attributes.UncompressedSize,
                                 attributes.CompressedSize, attributes.CompressedSize, attributes.GlobalModuleId)
                    + cpdHashToUstring(extension, CpdExtModuleImageHashOffset,
                                       length - CpdExtModuleImageHashOffset, true);
            }
            break;
        }
        case CPD_EXT_TYPE_CLIENT_SYSTEM_INFO: {
            CPD_EXT_CLIENT_SYSTEM_INFO sysInfo;
            if (reader.read(0, sysInfo)) {
                const UINT32 sku = (sysInfo.FwSkuAttributes >> 4) & 0x7;
                info += usprintf("\nFW SKU capabilities: %08Xh", sysInfo.FwSkuCapabilities)
                    + flagNamesToUstring(sysInfo.FwSkuCapabilities, skuCapabilities,
                                         sizeof(skuCapabilities) / sizeof(skuCapabilities[0]));
                info += usprintf("\nFW SKU attributes: %08Xh\nFirmware SKU: %u", sysInfo.FwSkuAttributes, sku);
                if (sku == 0) {
                    info += UString(" (corporate)");
                }
                else if (sku == 1) {
                    info += UString(" (consumer)");
                }
                else if (sku == 2) {
                    info += UString(" (slim)");
                }
                else if (sku == 5) {
                    info += UString(" (Chrome)");
                }
                info += usprintf("\nSilicon class: %u", (sysInfo.FwSkuAttributes >> 12) & 0xF);
            }
            break;
        }
        case CPD_EXT_TYPE_KEY_MANIFEST: {
            CPD_EXT_KEY_MANIFEST header;
            if (reader.read(0, header)) {
                info += usprintf("\nKey manifest type: %u", header.KeyManifestType);
                if (header.KeyManifestType == 1) {
                    info += UString(" (CSE ROT)");
                }
                else if (header.KeyManifestType == 2) {
                    info += UString(" (OEM)");
                }
                else if (header.KeyManifestType == 3) {
                    info += UString(" (OSSE)");
                }
                info += usprintf("\nSecurity version number: %u\nOEM ID: %Xh\nKey manifest ID: %Xh",
                                 header.KeyManifestSvn, header.OemId, header.KeyManifestId);
                headerSize = sizeof(header);
            }
            break;
        }
        case CPD_EXT_TYPE_SIGNED_PACKAGE_INFO: {
            CPD_EXT_SIGNED_PACKAGE_INFO header;
            if (reader.read(0, header)) {
                const UINT8* usage = header.UsageBitmap;
                info +=
                    UString("\nPackage name: ") + cpdNameToUstring(header.PackageName, sizeof(header.PackageName));
                info += usprintf("\nVersion control number: %Xh\nSecurity version number: %Xh\n"
                                 "Usage bitmap: %02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X",
                                 header.Vcn, header.Svn, usage[0], usage[1], usage[2], usage[3], usage[4],
                                 usage[5], usage[6], usage[7], usage[8], usage[9], usage[10], usage[11], usage[12],
                                 usage[13], usage[14], usage[15]);
                const UString usages = cpdUsagesToUstring(header.UsageBitmap);
                if (!usages.isEmpty()) {
                    info += UString("\nUsages: ") + usages;
                }
                info += usprintf("\nFirmware type: %Xh\nFirmware subtype: %Xh\nNVM compatibility: %Xh",
                                 header.FwType, header.FwSubType, header.NvmCompatibility & 0x3);
                headerSize = sizeof(header);
            }
            break;
        }
        case CPD_EXT_TYPE_ANTI_CLONING_SKU_ID: {
            CPD_EXT_ANTI_CLONING_SKU_ID header;
            if (reader.read(0, header)) {
                info += usprintf("\nSKU ID type: %Xh", header.SkuType);
                headerSize = sizeof(header);
            }
            break;
        }
        case CPD_EXT_TYPE_IMR_INFO: {
            CPD_EXT_IMR_INFO header;
            if (reader.read(0, header)) {
                info += usprintf("\nEntries: %u", header.EntryCount);
                headerSize = sizeof(header);
            }
            break;
        }
        case CPD_EXT_TYPE_BOOT_POLICY: {
            CPD_EXT_BOOT_POLICY policy;
            if (reader.read(0, policy)) {
                const UINT32 ibblHash = offsetof(CPD_EXT_BOOT_POLICY, IbblHash);
                const UINT32 ibbHash = offsetof(CPD_EXT_BOOT_POLICY, IbbHash);
                const UINT32 obbHash = offsetof(CPD_EXT_BOOT_POLICY, ObbHash);
                info += usprintf("\nNEM data size: %Xh pages\nIBBL hash algorithm: %Xh\nIBBL hash: ",
                                 policy.NemDataPages, policy.IbblHashAlgorithm)
                    + cpdHashToUstring(extension, ibblHash, sizeof(policy.IbblHash), false);
                info += usprintf("\nIBB hash algorithm: %Xh\nIBB hash: ", policy.IbbHashAlgorithm)
                    + cpdHashToUstring(extension, ibbHash, sizeof(policy.IbbHash), false);
                info += usprintf("\nOBB hash algorithm: %Xh\nOBB hash: ", policy.ObbHashAlgorithm)
                    + cpdHashToUstring(extension, obbHash, sizeof(policy.ObbHash), false);
                info += usprintf("\nIBB flags: %08Xh\nIBB MCHBAR: %" PRIX64 "h\nIBB VTDBAR: %" PRIX64 "h\n"
                                 "PMRL base: %Xh\nPMRL limit: %Xh\nPMRH base: %Xh\nPMRH limit: %Xh\n"
                                 "IBB entry point: %Xh\nIBB segments: %u\nVendor attributes size: %Xh",
                                 policy.IbbFlags, policy.IbbMchBar, policy.IbbVtdBar, policy.PmrlBase,
                                 policy.PmrlLimit, policy.PmrhBase, policy.PmrhLimit, policy.IbbEntryPoint,
                                 policy.IbbSegmentCount, policy.VendorAttributesSize);
            }
            break;
        }
        case CPD_EXT_TYPE_IFWI_PARTITION_MANIFEST: {
            CPD_EXT_IFWI_PARTITION_MANIFEST attrHeader;
            if (!reader.read(0, attrHeader)) {
                break;
            }
            UINT32 hashSize = attrHeader.HashSize;
            if (hashSize > sizeof(attrHeader.CompletePartitionHash)) {
                warning = usprintf("IFWI Partition Manifest hash size is %u, maximum allowed is %u, truncated",
                                   attrHeader.HashSize, (UINT32)sizeof(attrHeader.CompletePartitionHash));
                hashSize = sizeof(attrHeader.CompletePartitionHash);
            }
            info += UString("\nPartition name: ")
                + cpdNameToUstring(attrHeader.PartitionName, sizeof(attrHeader.PartitionName));
            info +=
                usprintf("\nPartition length: %Xh\nPartition version major: %Xh\nPartition version minor: %Xh\n"
                         "Data format version: %Xh\nInstance ID: %Xh\nHash algorithm: %Xh\nHash size: %Xh\n"
                         "Action on update: %Xh",
                         attrHeader.CompletePartitionLength, attrHeader.PartitionVersionMajor,
                         attrHeader.PartitionVersionMinor, attrHeader.DataFormatVersion, attrHeader.InstanceId,
                         attrHeader.HashAlgorithm, attrHeader.HashSize, attrHeader.ActionOnUpdate);
            info +=
                UString("\nSupport multiple instances: ") + (attrHeader.SupportMultipleInstances ? "Yes" : "No");
            info += UString("\nSupport API version based update: ")
                + (attrHeader.SupportApiVersionBasedUpdate ? "Yes" : "No");
            info += UString("\nObey full update rules: ") + (attrHeader.ObeyFullUpdateRules ? "Yes" : "No");
            info += UString("\nIFR enable only: ") + (attrHeader.IfrEnableOnly ? "Yes" : "No");
            info += UString("\nAllow cross point update: ") + (attrHeader.AllowCrossPointUpdate ? "Yes" : "No");
            info += UString("\nAllow cross hotfix update: ") + (attrHeader.AllowCrossHotfixUpdate ? "Yes" : "No");
            info += UString("\nPartial update only: ") + (attrHeader.PartialUpdateOnly ? "Yes" : "No");
            info += UString("\nNot measured: ") + (attrHeader.NotMeasured ? "Yes" : "No");
            // The private flags follow the hash
            const UINT32 hashOffset = offsetof(CPD_EXT_IFWI_PARTITION_MANIFEST, CompletePartitionHash);
            UINT32 privateFlags = 0;
            if (reader.read(hashOffset + hashSize, privateFlags)) {
                info += UString("\nIgnore FWU disable policy: ")
                    + ((privateFlags & CPD_EXT_IFWI_PARTITION_FLAG_PRIVATE_IGNORE_FWU_DISABLE_POLICY) ? "Yes"
                                                                                                      : "No");
            }
            // This hash is stored reversed
            info += UString("\nPartition hash: ") + cpdHashToUstring(extension, hashOffset, hashSize, true);
            break;
        }
        case CPD_EXT_TYPE_IOM_METADATA:
        case CPD_EXT_TYPE_MGP_METADATA:
        case CPD_EXT_TYPE_TBT_METADATA:
            if (length >= sizeof(CPD_EXT_TCSS_METADATA)) {
                headerSize = sizeof(CPD_EXT_TCSS_METADATA);
            }
            break;
        case CPD_EXT_TYPE_IV_METADATA: {
            // A key revocation extension in a manifest holds a whole manifest
            CPD_EXT_IV_METADATA metadata;
            if (inMetadata && reader.read(0, metadata)) {
                info += UString("\nIV: ")
                    + cpdHashToUstring(extension, offsetof(CPD_EXT_IV_METADATA, Iv), sizeof(metadata.Iv), false);
                info += UString("\nImage hash: ")
                    + cpdHashToUstring(extension, offsetof(CPD_EXT_IV_METADATA, ImageHash),
                                       sizeof(metadata.ImageHash), false);
            }
            break;
        }
        case CPD_EXT_TYPE_IPL_METADATA: {
            if (inMetadata) {
                CPD_EXT_IPL_METADATA metadata;
                if (reader.read(0, metadata)) {
                    info += usprintf("\nParameters: %08Xh %08Xh %08Xh %08Xh", metadata.Parameters[0],
                                     metadata.Parameters[1], metadata.Parameters[2], metadata.Parameters[3]);
                }
            }
            else {
                CPD_EXT_SUB_BINARY_INFO header;
                if (reader.read(0, header)) {
                    info += usprintf("\nEntries: %u", header.EntryCount);
                    headerSize = sizeof(header);
                }
            }
            break;
        }
        case CPD_EXT_TYPE_RID_METADATA: {
            CPD_EXT_RID_METADATA metadata;
            if (reader.read(0, metadata)) {
                info += UString("\nRIDs:");
                for (UINT32 i = 0; i < sizeof(metadata.Rids) / sizeof(metadata.Rids[0]); i++) {
                    info += usprintf(" %04Xh", metadata.Rids[i]);
                }
            }
            break;
        }
        case CPD_EXT_TYPE_GMF_CERTIFICATE: {
            CPD_EXT_GMF_CERTIFICATE header;
            if (reader.read(0, header)) {
                info += usprintf("\nCertificate size: %Xh (%u)", header.CertificateSize, header.CertificateSize);
            }
            break;
        }
        case CPD_EXT_TYPE_DWORD_LIST: {
            CPD_EXT_DWORD_LIST header;
            if (reader.read(0, header)) {
                info += usprintf("\nEntries: %u", header.EntryCount);
                headerSize = sizeof(header);
            }
            break;
        }
        case CPD_EXT_TYPE_KEY_MANIFEST_EXT: {
            CPD_EXT_KEY_MANIFEST_V2 header;
            if (reader.read(0, header)) {
                info += usprintf("\nKey manifest type: %u\nOEM ID: %Xh\nKey manifest ID: %Xh\nKeys: %u",
                                 header.KeyManifestType, header.OemId, header.KeyManifestId, header.KeyCount);
                headerSize = sizeof(header);
            }
            break;
        }
        case CPD_EXT_TYPE_SIGNED_PACKAGE_INFO_EXT: {
            CPD_EXT_SIGNED_PACKAGE_INFO_V2 header;
            if (reader.read(0, header)) {
                info +=
                    UString("\nPackage name: ") + cpdNameToUstring(header.PackageName, sizeof(header.PackageName));
                info += usprintf("\nVersion control number: %Xh\nSecurity version number: %Xh\nUsage: %Xh\n"
                                 "Firmware type: %Xh\nFirmware subtype: %Xh\nModules: %u",
                                 header.Vcn, header.Svn, header.Usage, header.FwType, header.FwSubType,
                                 header.ModuleCount);
                headerSize = sizeof(header);
            }
            break;
        }
        case CPD_EXT_TYPE_PARTITION_ENCRYPTION: {
            CPD_EXT_PARTITION_ENCRYPTION_INFO encryption;
            if (reader.read(0, encryption)) {
                info += UString("\nTest vector: ")
                    + cpdHashToUstring(extension, offsetof(CPD_EXT_PARTITION_ENCRYPTION_INFO, TestVector),
                                       sizeof(encryption.TestVector), false);
                info += UString("\nTest vector IV: ")
                    + cpdHashToUstring(extension, offsetof(CPD_EXT_PARTITION_ENCRYPTION_INFO, TestVectorIv),
                                       sizeof(encryption.TestVectorIv), false);
                info += usprintf("\nWrap key SVN: %u", encryption.WrapKeySvn);
                info += UString("\nWrapped CEK IV: ")
                    + cpdHashToUstring(extension, offsetof(CPD_EXT_PARTITION_ENCRYPTION_INFO, WrappedCekIv),
                                       sizeof(encryption.WrappedCekIv), false);
                info += UString("\nWrapped CEK: ")
                    + cpdHashToUstring(extension, offsetof(CPD_EXT_PARTITION_ENCRYPTION_INFO, WrappedCek),
                                       sizeof(encryption.WrappedCek), false);
            }
            break;
        }
        case CPD_EXT_TYPE_SPS_PLATFORM_ID: {
            CPD_EXT_SPS_PLATFORM_ID platform;
            if (reader.read(0, platform)) {
                info += UString("\nFirmware type: ") + cpdNameToUstring(platform.FwType, sizeof(platform.FwType));
                info += UString("\nPlatform: ") + cpdNameToUstring(platform.Platform, sizeof(platform.Platform));
            }
            break;
        }
    }
    return info;
}

// Returns the size of the entry at offset in the entries of an extension, 0 when none fits, and its name and info
static UINT32 cpdExtensionEntry(const UINT32 type, const bool inMetadata, const UByteArray & header,
                                const UByteArray & entries, const UINT32 offset, const UINT32 number,
                                UString & name, UString & info)
{
    static const char* const bootTypeFlags[] = { "normal",   "HAP",       "HMRFPO",   "temporary disable",
                                                 "recovery", "safe mode", "FW update" };
    static const char* const initFlowFlags[] = {
        "IBL", "removable", "init immediately", "restart policy", "CM0 with UMA", "CM0 without UMA", "CM3"
    };
    const ByteReader reader(entries);
    const UINT32 entriesSize = (UINT32)entries.size();
    switch (type) {
        case CPD_EXT_TYPE_SYSTEM_INFO: {
            CPD_EXT_SYSTEM_INFO_ENTRY entry;
            if (!reader.read(offset, entry)) {
                return 0;
            }
            name = cpdNameToUstring(entry.Name, sizeof(entry.Name));
            info = usprintf("Version major: %Xh\nVersion minor: %Xh\nUser ID: %Xh\nKey usage: %Xh\nFlags: %02Xh",
                            entry.VersionMajor, entry.VersionMinor, entry.UserId, entry.KeyUsage, entry.Flags);
            return sizeof(entry);
        }
        case CPD_EXT_TYPE_INIT_SCRIPT: {
            // Entries are 24 or 28 bytes, so the count gives their size
            CPD_EXT_INIT_SCRIPT script;
            CPD_EXT_INIT_SCRIPT_ENTRY entry;
            if (!ByteReader(header).read(0, script)
                || script.EntryCount == 0
                || entriesSize % script.EntryCount != 0
                || !reader.read(offset, entry)) {
                return 0;
            }
            const UINT32 entrySize = entriesSize / script.EntryCount;
            if (entrySize != sizeof(entry) && entrySize != sizeof(entry) + sizeof(UINT32)) {
                return 0;
            }
            name = cpdNameToUstring(entry.ModuleName, sizeof(entry.ModuleName));
            info =
                UString("Partition name: ") + cpdNameToUstring(entry.PartitionName, sizeof(entry.PartitionName));
            info += usprintf("\nInit flow flags: %08Xh", entry.InitFlowFlags)
                + flagNamesToUstring(entry.InitFlowFlags, initFlowFlags,
                                     sizeof(initFlowFlags) / sizeof(initFlowFlags[0]));
            info += usprintf("\nBoot type flags: %08Xh", entry.BootTypeFlags)
                + flagNamesToUstring(entry.BootTypeFlags, bootTypeFlags,
                                     sizeof(bootTypeFlags) / sizeof(bootTypeFlags[0]));
            return entrySize;
        }
        case CPD_EXT_TYPE_FEATURE_PERMISSIONS: {
            CPD_EXT_FEATURE_PERMISSIONS_ENTRY entry;
            if (!reader.read(offset, entry)) {
                return 0;
            }
            name = usprintf("Feature %u", number);
            info = usprintf("User ID: %Xh", entry.UserId);
            return sizeof(entry);
        }
        case CPD_EXT_TYPE_PARTITION_INFO: {
            CPD_EXT_PARTITION_INFO_MODULE entry;
            if (!reader.read(offset, entry)) {
                return 0;
            }
            name = cpdNameToUstring(entry.Name, sizeof(entry.Name));
            info = usprintf("Type: %Xh", entry.Type);
            if (entry.Type == 0) {
                info += UString(" (process)");
            }
            else if (entry.Type == 1) {
                info += UString(" (shared library)");
            }
            else if (entry.Type == 2) {
                info += UString(" (data)");
            }
            info +=
                usprintf("\nCompression type: %Xh\nMetadata size: %Xh (%u)\nMetadata hash: ", entry.Compression,
                         entry.MetadataSize, entry.MetadataSize)
                + cpdHashToUstring(entries, offset + (UINT32)offsetof(CPD_EXT_PARTITION_INFO_MODULE, MetadataHash),
                                   sizeof(entry.MetadataHash), true);
            return sizeof(entry);
        }
        case CPD_EXT_TYPE_PROCESS_ATTRIBUTES: {
            UINT16 groupId = 0;
            if (!reader.read(offset, groupId)) {
                return 0;
            }
            name = usprintf("Group %Xh", groupId);
            info = usprintf("Group ID: %Xh", groupId);
            return sizeof(groupId);
        }
        case CPD_EXT_TYPE_THREAD_ATTRIBUTES: {
            CPD_EXT_THREAD_ENTRY entry;
            if (!reader.read(offset, entry)) {
                return 0;
            }
            name = usprintf("Thread %u", number);
            info = usprintf("Stack size: %Xh (%u)\nFlags: %08Xh\nScheduling policy: %08Xh", entry.StackSize,
                            entry.StackSize, entry.Flags, entry.SchedulingPolicy);
            return sizeof(entry);
        }
        case CPD_EXT_TYPE_DEVICE_TYPE: {
            CPD_EXT_DEVICE_ENTRY entry;
            if (!reader.read(offset, entry)) {
                return 0;
            }
            name = usprintf("Device %Xh", entry.DeviceId);
            info = usprintf("Device ID: %08Xh", entry.DeviceId);
            return sizeof(entry);
        }
        case CPD_EXT_TYPE_MMIO_RANGE: {
            CPD_EXT_MMIO_RANGE_ENTRY entry;
            if (!reader.read(offset, entry)) {
                return 0;
            }
            name = usprintf("MMIO range %u", number);
            info = usprintf("Base address: %Xh\nSize limit: %Xh\nFlags: %08Xh", entry.BaseAddress, entry.SizeLimit,
                            entry.Flags);
            return sizeof(entry);
        }
        case CPD_EXT_TYPE_SPEC_FILE_PRODUCER: {
            CPD_EXT_SPEC_FILE_PRODUCER_ENTRY entry;
            if (!reader.read(offset, entry)) {
                return 0;
            }
            name = cpdNameToUstring(entry.Name, sizeof(entry.Name));
            info = usprintf("Access mode: %04Xh\nUser ID: %Xh\nGroup ID: %Xh\nMinor number: %Xh", entry.AccessMode,
                            entry.UserId, entry.GroupId, entry.MinorNumber);
            return sizeof(entry);
        }
        case CPD_EXT_TYPE_LOCKED_RANGES: {
            CPD_EXT_LOCKED_RANGE_ENTRY entry;
            if (!reader.read(offset, entry)) {
                return 0;
            }
            name = usprintf("Range %u", number);
            info = usprintf("Base: %Xh\nSize: %Xh (%u)", entry.RangeBase, entry.RangeSize, entry.RangeSize);
            return sizeof(entry);
        }
        case CPD_EXT_TYPE_USER_INFO: {
            // Most firmware adds a working directory to each entry; take that form when the length allows it
            const UINT32 longEntrySize = (UINT32)sizeof(CPD_EXT_USER_INFO_ENTRY) + CpdExtUserInfoWorkingDirSize;
            const UINT32 entrySize =
                (entriesSize % longEntrySize == 0) ? longEntrySize : (UINT32)sizeof(CPD_EXT_USER_INFO_ENTRY);
            CPD_EXT_USER_INFO_ENTRY entry;
            if (!reader.fits(offset, entrySize) || !reader.read(offset, entry)) {
                return 0;
            }
            info = usprintf(
                "User ID: %Xh\nNV storage quota: %Xh (%u)\nRAM storage quota: %Xh (%u)\nWOP quota: %Xh (%u)",
                entry.UserId, entry.NvStorageQuota, entry.NvStorageQuota, entry.RamStorageQuota,
                entry.RamStorageQuota, entry.WopQuota, entry.WopQuota);
            name = usprintf("User %Xh", entry.UserId);
            if (entrySize == longEntrySize) {
                UByteArray dir = entries.mid(offset + (UINT32)sizeof(entry), CpdExtUserInfoWorkingDirSize);
                const UString workingDir = uFromLatin1(dir.constData(), (size_t)dir.size());
                info += UString("\nWorking directory: ") + workingDir;
                if (!workingDir.isEmpty()) {
                    name = workingDir;
                }
            }
            return entrySize;
        }
        case CPD_EXT_TYPE_KEY_MANIFEST: {
            CPD_EXT_KEY_MANIFEST_ENTRY entry;
            if (!reader.read(offset, entry)) {
                return 0;
            }
            const UINT8* usage = entry.UsageBitmap;
            name = usprintf("Key %u", number);
            info = usprintf("Usage bitmap: %02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X",
                            usage[0], usage[1], usage[2], usage[3], usage[4], usage[5], usage[6], usage[7],
                            usage[8], usage[9], usage[10], usage[11], usage[12], usage[13], usage[14], usage[15]);
            const UString usages = cpdUsagesToUstring(entry.UsageBitmap);
            if (!usages.isEmpty()) {
                info += UString("\nUsages: ") + usages;
            }
            info += usprintf("\nPolicy: %02Xh\nHash algorithm: %Xh\nHash size: %Xh\nHash: ", entry.Policy,
                             entry.HashAlgorithm, entry.HashSize)
                + cpdHashToUstring(entries, offset + (UINT32)sizeof(entry), entry.HashSize, false);
            return (UINT32)sizeof(entry) + entry.HashSize;
        }
        case CPD_EXT_TYPE_SIGNED_PACKAGE_INFO:
        case CPD_EXT_TYPE_SIGNED_PACKAGE_INFO_EXT: {
            CPD_EXT_SIGNED_PACKAGE_INFO_MODULE entry;
            if (!reader.read(offset, entry)) {
                return 0;
            }
            // Extended entries always end in a SHA-384 hash and leave its size zero
            const UINT32 hashSize =
                (type == CPD_EXT_TYPE_SIGNED_PACKAGE_INFO_EXT) ? SHA384_HASH_SIZE : entry.HashSize;
            name = cpdNameToUstring(entry.Name, sizeof(entry.Name));
            // This hash is stored reversed
            info = usprintf("Type: %Xh\nHash algorithm: %Xh\nHash size: %Xh (%u)\n", entry.Type,
                            entry.HashAlgorithm, entry.HashSize, entry.HashSize);
            info += usprintf("Metadata size: %Xh (%u)\nMetadata hash: ", entry.MetadataSize, entry.MetadataSize)
                + cpdHashToUstring(entries, offset + CpdExtSignedPkgMetadataHashOffset, hashSize, true);
            return (UINT32)CpdExtSignedPkgMetadataHashOffset + hashSize;
        }
        case CPD_EXT_TYPE_ANTI_CLONING_SKU_ID: {
            // A 32- or 48-byte hash makes an entry 68 or 84 bytes long
            const UINT32 shortEntrySize = (UINT32)sizeof(CPD_EXT_ANTI_CLONING_SKU_ID_ENTRY)
                + SHA256_HASH_SIZE
                + CpdExtAntiCloningSkuIdEntryTailSize;
            const UINT32 hashSize = (entriesSize % shortEntrySize == 0) ? SHA256_HASH_SIZE : SHA384_HASH_SIZE;
            CPD_EXT_ANTI_CLONING_SKU_ID_ENTRY entry;
            if (!reader.read(offset, entry)) {
                return 0;
            }
            name = usprintf("Chunk %u", entry.Chunk);
            info = usprintf("Size: %Xh (%u)\nDate: %04X-%02X-%02X\nHash: ", entry.Size, entry.Size, entry.Year,
                            entry.Month, entry.Day)
                + cpdHashToUstring(entries, offset + (UINT32)sizeof(entry), hashSize, false);
            return (UINT32)sizeof(entry) + hashSize + CpdExtAntiCloningSkuIdEntryTailSize;
        }
        case CPD_EXT_TYPE_IMR_INFO:     name = usprintf("Range %u", number); return CpdExtImrInfoEntrySize;
        case CPD_EXT_TYPE_IOM_METADATA:
        case CPD_EXT_TYPE_MGP_METADATA:
        case CPD_EXT_TYPE_TBT_METADATA: {
            CPD_EXT_TCSS_HASH_ENTRY entry;
            if (!reader.read(offset, entry) || entry.HashSize > SHA384_HASH_SIZE) {
                return 0;
            }
            name = usprintf("Hash %u", number);
            info = usprintf("Hash type: %Xh\nHash algorithm: %Xh\nHash size: %Xh\nHash: ", entry.HashType,
                            entry.HashAlgorithm, entry.HashSize)
                + cpdHashToUstring(entries, offset + (UINT32)sizeof(entry), entry.HashSize, false);
            return (UINT32)sizeof(entry) + entry.HashSize;
        }
        case CPD_EXT_TYPE_SUB_BINARY_INFO: {
            CPD_EXT_SUB_BINARY_INFO_ENTRY entry;
            if (inMetadata || !reader.read(offset, entry)) {
                return 0;
            }
            name = cpdNameToUstring(entry.Name, sizeof(entry.Name));
            info = usprintf("Version: %u.%u.%u.%u\nMetadata: %08Xh", entry.VersionMajor, entry.VersionMinor,
                            entry.VersionHotfix, entry.VersionBuild, entry.Metadata);
            return sizeof(entry);
        }
        case CPD_EXT_TYPE_KEY_MANIFEST_EXT: {
            CPD_EXT_KEY_MANIFEST_V2_ENTRY entry;
            if (!reader.read(offset, entry)) {
                return 0;
            }
            name = usprintf("Key %u", number);
            info =
                usprintf("Usage: %Xh\nKey type: %Xh\nFlags: %02Xh\nHash algorithm: %Xh\nMinimal SVN: %u\nHash: ",
                         entry.Usage, entry.KeyType, entry.Flags, entry.HashAlgorithm, entry.MinimalSvn)
                + cpdHashToUstring(entries, offset + (UINT32)offsetof(CPD_EXT_KEY_MANIFEST_V2_ENTRY, Hash),
                                   sizeof(entry.Hash), false);
            return sizeof(entry);
        }
        case CPD_EXT_TYPE_DWORD_LIST: {
            UINT32 value = 0;
            if (!reader.read(offset, value)) {
                return 0;
            }
            name = usprintf("Entry %u", number);
            info = usprintf("Value: %08Xh", value);
            return sizeof(value);
        }
        case CPD_EXT_TYPE_TARGET_PLATFORM_LIST: {
            UINT64 hardwareId = 0;
            if (!reader.read(offset, hardwareId)) {
                return 0;
            }
            name = usprintf("Platform %u", number);
            info = UString("Hardware ID: ") + cpdHashToUstring(entries, offset, sizeof(hardwareId), false);
            return sizeof(hardwareId);
        }
    }
    return 0;
}

// The instance ID of a code partition is in one of two extensions of its manifest
static bool cpdInstanceId(const UINT32 type, const UByteArray & extension, UINT32 & instanceId)
{
    const ByteReader reader(extension);
    CPD_EXT_PARTITION_INFO partitionInfo;
    CPD_EXT_IFWI_PARTITION_MANIFEST partitionManifest;
    if (type == CPD_EXT_TYPE_PARTITION_INFO && reader.read(0, partitionInfo))
        instanceId = partitionInfo.InstanceId;
    else if (type == CPD_EXT_TYPE_IFWI_PARTITION_MANIFEST && reader.read(0, partitionManifest))
        instanceId = partitionManifest.InstanceId;
    else
        return false;
    return true;
}

USTATUS FfsParser::parseCpdExtensionsArea(const UModelIndex & index, const UINT32 localOffset)
{
    if (!index.isValid()) {
        return U_INVALID_PARAMETER;
    }

    // Two types mean one thing in a metadata partition and another in a manifest
    const bool inMetadata = model->subtype(index) == Subtypes::MetadataCpdPartition;
    // A table can have several partitions of these names, such as a LOCL for each language, and from ME 11 on only
    // the instance ID in the manifest tells them apart
    const UModelIndex partition = index.parent();
    const UString partitionName = model->name(partition);
    bool needsInstance = !inMetadata
        && (partitionName == UString("LOCL")
            || partitionName == UString("WCOD")
            || partitionName == UString("PCOD")
            || partitionName == UString("DCOD"));
    UByteArray body = model->body(index);
    const ByteReader reader(body);
    UINT32 offset = 0;
    UINT32 bodySize = (UINT32)body.size();
    CPD_EXTENTION_HEADER extHeader;
    while (reader.read(offset, extHeader)) {
        if (extHeader.Length > 0 && bodySize - offset >= extHeader.Length) {
            UByteArray extension = body.mid(offset, extHeader.Length);
            UString name = cpdExtensionTypeToUstring(extHeader.Type, inMetadata);
            const bool known = !name.isEmpty();
            if (!known) {
                name = usprintf("Unknown %08Xh", extHeader.Type);
            }

            // The fixed part of an extension with entries is its item's header, and the entries its children
            UINT32 headerSize = 0;
            UString warning;
            UString info = usprintf("Type: %Xh", extHeader.Type)
                + cpdExtensionInfo(extHeader.Type, inMetadata, extension, headerSize, warning);
            UModelIndex extIndex =
                model->addItem(offset + localOffset, Types::CpdExtension, 0, name, UString(), info,
                               extension.left(headerSize), extension.mid(headerSize), UByteArray(), Fixed, index);
            if (headerSize > 0) {
                parseCpdExtensionEntries(extIndex, extHeader.Type, inMetadata);
            }
            UINT32 instanceId = 0;
            if (needsInstance && cpdInstanceId(extHeader.Type, extension, instanceId)) {
                model->setText(partition, usprintf("Instance %Xh", instanceId));
                model->addInfoLine(partition, usprintf("Instance ID: %Xh", instanceId));
                needsInstance = false;
            }
            if (!warning.isEmpty()) {
                msgWarning(CpdMessages::ExtensionHashTooBig, warning, extIndex);
            }
            if (!known) {
                msgWarning(CpdMessages::ExtensionTypeUnknown,
                           usprintf("CPD extension of unknown type %Xh found", extHeader.Type), extIndex);
            }

            offset += extHeader.Length;
        }
        else
            break;
    }

    // Check if we parsed everything, add the rest at the end as padding
    if (offset < bodySize) {
        UByteArray padding = body.mid(offset, bodySize - offset);

        // Add tree item
        addPadding(model, offset + localOffset, padding, index);
    }

    return U_SUCCESS;
}

USTATUS FfsParser::parseCpdExtensionEntries(const UModelIndex & index, const UINT32 type, const bool inMetadata)
{
    if (!index.isValid()) {
        return U_INVALID_PARAMETER;
    }

    UByteArray header = model->header(index);
    UByteArray body = model->body(index);
    // Child offsets are relative to the start of this item, so they include its header
    const UINT32 headerSize = (UINT32)header.size();
    const UINT32 bodySize = (UINT32)body.size();
    UINT32 offset = 0;
    for (UINT32 number = 0; offset < bodySize; number++) {
        UString name, info;
        const UINT32 entrySize = cpdExtensionEntry(type, inMetadata, header, body, offset, number, name, info);
        if (entrySize == 0 || entrySize > bodySize - offset) {
            break;
        }
        model->addItem(headerSize + offset, Types::CpdExtensionEntry, 0, name, UString(), info, UByteArray(),
                       body.mid(offset, entrySize), UByteArray(), Fixed, index);
        offset += entrySize;
    }

    // Check if we parsed everything, add the rest at the end as padding
    if (offset < bodySize) {
        UByteArray padding = body.mid(offset, bodySize - offset);

        // Add tree item
        addPadding(model, headerSize + offset, padding, index);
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


// More or less AMD-specific, but can be used as common
USTATUS FfsParser::findByRange(const UINT32 base, const UINT32 size, const UModelIndex & index,
                               UModelIndex & found)
{
    if (model->holdsUnpackedData(index))
        return U_ITEM_NOT_FOUND;

    // Sort by inserting
    for (int i = 0; i < model->rowCount(index); i++) {
        UModelIndex current = model->index(i, 0, index);
        UINT32 currentSize = model->fullSize(current);

        // Must be within the existing region
        if (base < model->base(current) || (base + size) > (model->base(current) + currentSize))
            continue;
        found = current;
        if ((base == model->base(current)) && (size == currentSize))
            return U_SUCCESS;

        findByRange(base, size, current, found);

        return U_SUCCESS;
    }
    return U_ITEM_NOT_FOUND;
}

USTATUS FfsParser::insertByRange(UINT32 offset, const UINT8 type, const UINT8 subtype, const UString name,
                                 const UString text, const UString info, const UINT32 hdrSize,
                                 const UINT32 bodySize, const UINT32 tailSize, const UModelIndex & parent,
                                 UModelIndex & index)
{
    UModelIndex containerIndex = imageIndex(parent);
    const UString parentName = model->type(parent) == Types::Image ? UString() : model->name(parent);
    const UINT32 imageBase = model->base(containerIndex) + offset;
    const UINT32 imageSize = model->fullSize(containerIndex);
    if (offset >= imageSize) {
        msgError(PspMessages::ItemOutsideImage,
                 name + usprintf(" at offset %Xh is outside of the image, skipped", offset), parent);
        return U_INVALID_PARAMETER;
    }
    const UINT64 requestedSize = (UINT64)hdrSize + bodySize + tailSize;
    const UINT32 fullSize = offset + requestedSize > imageSize ? imageSize - offset : (UINT32)requestedSize;

    UModelIndex foundIndex;
    USTATUS result = findByRange(imageBase, fullSize, containerIndex, foundIndex);
    UString parentInfo = UString("Parent: ");
    if (model->type(parent) == Types::DirectoryTableEntry) {
        parentInfo += model->name(model->parent(parent))
            + usprintf(" (entry %d), ", static_cast<TreeItem*>(parent.internalPointer())->row() + 1)
            + pspPlaceInfo(parent, model->base(model->parent(parent)) - model->base(containerIndex));
    }
    else
        parentInfo += model->name(parent)
            + UString(", ")
            + pspPlaceInfo(parent, model->base(parent) - model->base(containerIndex));
    if (result == U_SUCCESS && foundIndex.isValid()) {
        if (model->type(foundIndex) == type
            && model->subtype(foundIndex) == subtype
            && model->base(foundIndex) == imageBase
            && model->fullSize(foundIndex) == fullSize) {
            index = foundIndex;
            if (static_cast<TreeItem*>(parent.internalPointer())
                != static_cast<TreeItem*>(index.internalPointer())->parent())
                model->addInfoLine(index, parentInfo);
            msgInfo(PspMessages::ItemAlreadyAdded,
                    usprintf("Skipping already added item at %Xh: ", offset) + model->name(index), index);
            return U_DIR_ALREADY_EXIST;
        }
        containerIndex = foundIndex;
    }
    // Children lie in the body of their container, an item that would overlap its header or tail is skipped
    const UINT64 bodyBase = (UINT64)model->base(containerIndex) + model->headerSize(containerIndex);
    if (imageBase < bodyBase || (UINT64)imageBase + fullSize > bodyBase + model->bodySize(containerIndex)) {
        msgError(PspMessages::ItemOverlapsHeader,
                 name
                     + usprintf(" at offset %Xh overlaps the header or tail of ", offset)
                     + model->name(containerIndex)
                     + UString(", skipped"),
                 parent);
        return U_INVALID_PARAMETER;
    }

    int level = 0;
    for (UModelIndex current = containerIndex; current.isValid(); current = current.parent())
        level++;
    if (level > AMD_MAX_NESTING_LEVEL) {
        msgWarning(PspMessages::ItemNestedTooDeep,
                   name
                       + usprintf(" at offset %Xh would be nested more than %d levels "
                                  "deep, skipped",
                                  offset, AMD_MAX_NESTING_LEVEL),
                   parent);
        return U_INVALID_PARAMETER;
    }

    // What is in a volume or in the parsed contents of a PSP file is complete, a PSP structure in it is
    // skipped, except for a PSP file added into a volume after the volume is parsed
    if (!imageState.amd.insertAnywhere && !isAmdContainer(containerIndex)) {
        msgWarning(PspMessages::ItemInsideAnother,
                   name
                       + usprintf(" at offset %Xh is inside ", offset)
                       + model->name(containerIndex)
                       + UString(", skipped"),
                   parent);
        return U_INVALID_PARAMETER;
    }

    // Sort by inserting. No child contains the item, one it would overlap is already there, so it is skipped.
    UINT8 mode = CREATE_MODE_APPEND;
    UModelIndex insertIndex = containerIndex;
    TreeItem* parentItem = static_cast<TreeItem*>(containerIndex.internalPointer());
    // The base of a child is the base of its container plus its offset, computing it from the root
    // for every child made inserts into wide containers quadratic
    const UINT32 containerBase = model->base(containerIndex);
    for (int i = 0; i < model->rowCount(containerIndex); i++) {
        UModelIndex current = model->index(i, 0, containerIndex);
        const UINT32 currentBase = containerBase + model->offset(current);
        if ((UINT64)currentBase < (UINT64)imageBase + fullSize
            && (UINT64)imageBase < (UINT64)currentBase + model->fullSize(current)) {
            msgError(
                PspMessages::ItemsOverlap,
                name + usprintf(" at offset %Xh overlaps ", offset) + model->name(current) + UString(", skipped"),
                parent);
            return U_INVALID_PARAMETER;
        }
        if (currentBase > imageBase) {
            mode = CREATE_MODE_BEFORE;
            insertIndex = current;
            parentItem = static_cast<TreeItem*>(containerIndex.internalPointer());
            break;
        }
    }

    const UINT32 realHdrSize = hdrSize > fullSize ? fullSize : hdrSize;
    const UINT32 realBodySize = bodySize > fullSize - realHdrSize ? fullSize - realHdrSize : bodySize;
    const UINT32 realTailSize =
        tailSize > fullSize - realHdrSize - realBodySize ? fullSize - realHdrSize - realBodySize : tailSize;
    UString itemInfo = info;
    if (static_cast<TreeItem*>(parent.internalPointer()) != parentItem)
        itemInfo += parentInfo;

    // Add directory file tree item
    const UINT32 hdrOffset = imageBase - model->base(containerIndex);
    const UINT32 bodyOffset = hdrOffset + realHdrSize;
    const UINT32 tailOffset = bodyOffset + realBodySize;
    const UByteArray containerImage = model->full(containerIndex);
    index =
        model->addItem(hdrOffset, type, subtype, name, text, itemInfo, containerImage.mid(hdrOffset, realHdrSize),
                       containerImage.mid(bodyOffset, realBodySize), containerImage.mid(tailOffset, realTailSize),
                       Fixed, insertIndex, mode);

    return U_SUCCESS;
}


// PSP and BIOS directories number their entry types separately, so the same value can name
// different files in each, and each directory has its own names
UString FfsParser::pspFileName(const UINT8 type)
{
    UString fileName;

    switch (type) {
        case AMD_FW_PSP_PUBKEY:           fileName = "AMD public key"; break;
        case AMD_FW_PSP_BOOTLOADER:       fileName = "PSP initial bootloader"; break;
        case AMD_FW_PSP_SECURED_OS:       fileName = "PSP secured OS"; break;
        case AMD_FW_PSP_RECOVERY:         fileName = "PSP recovery bootloader"; break;
        case AMD_FW_PSP_NVRAM:            fileName = "PSP NVRAM"; break;
        case AMD_FW_RTM_PUBKEY:           fileName = "BIOS RTM public key"; break;
        case AMD_FW_BIOS_RTM:             fileName = "BIOS RTM firmware"; break;
        case AMD_FW_BIOS_RTM_SIG:         fileName = "BIOS RTM signature"; break;
        case AMD_FW_PSP_SMU_FIRMWARE:     fileName = "SMU firmware"; break;
        case AMD_FW_PSP_SECURED_DEBUG:    fileName = "AMD secure debug key"; break;
        case AMD_FW_ABL_PUBKEY:           fileName = "OEM ABL public key"; break;
        case AMD_PSP_FUSE_CHAIN:          fileName = "PSP fuse chain"; break;
        case AMD_FW_PSP_TRUSTLETS:        fileName = "PSP trustlets"; break;
        case AMD_FW_PSP_TRUSTLETKEY:      fileName = "PSP trustlet key"; break;
        case AMD_FW_AGESA_RESUME:         fileName = "AGESA resume firmware"; break;
        case AMD_FW_PSP_SMU_FIRMWARE2:    fileName = "SMU firmware 2"; break;
        case AMD_DEBUG_UNLOCK:            fileName = "PSP debug unlock"; break;
        case AMD_PSP_MCLF_TRUSTLETS:      fileName = "PSP MCLF trustlets"; break;
        case AMD_FW_PSP_TEEIPKEY:         fileName = "PSP TEE IP key"; break;
        case AMD_SEV_DRIVER:              fileName = "SEV driver"; break;
        case AMD_BOOT_DRIVER:             fileName = "Boot driver"; break;
        case AMD_SOC_DRIVER:              fileName = "SoC driver"; break;
        case AMD_DEBUG_DRIVER:            fileName = "Debug driver"; break;
        case AMD_INTERFACE_DRIVER:        fileName = "Interface driver"; break;
        case AMD_HW_IPCFG:                fileName = "HW IP configuration"; break;
        case AMD_WRAPPED_IKEK:            fileName = "Wrapped iKEK"; break;
        case AMD_TOKEN_UNLOCK:            fileName = "Token unlock"; break;
        case AMD_FW_PSP_DIAG_BL:          fileName = "PSP diagnostic bootloader"; break;
        case AMD_FW_REG_ACCESS_POLICY:    fileName = "Register access policy"; break;
        case AMD_MP2_FW:                  fileName = "MP2 firmware"; break;
        case AMD_FW_MP2_FW2:              fileName = "MP2 firmware 2"; break;
        case AMD_FW_USER_MODE_UNIT_TEST:  fileName = "User mode unit test"; break;
        case AMD_DRIVER_ENTRIES:          fileName = "Driver entries"; break;
        case AMD_FW_KVM_IMAGE:            fileName = "KVM image"; break;
        case AMD_FW_MP5:                  fileName = "MP5 firmware"; break;
        case AMD_FW_EMBEDDED_FW_STRUCT:   fileName = "Embedded firmware structure"; break;
        case AMD_FW_TEE_WRITE_ONCE_NVRAM: fileName = "TEE write-once NVRAM"; break;
        case AMD_S0I3_DRIVER:             fileName = "S0i3 driver"; break;
        case AMD_FW_PREMIUM_MP0_DXIO:     fileName = "Premium chipset MP0 DXIO firmware"; break;
        case AMD_FW_PREMIUM_MP1:          fileName = "Premium chipset MP1 firmware"; break;
        case AMD_ABL0:                    fileName = "AGESA bootloader stage 0"; break;
        case AMD_ABL1:                    fileName = "AGESA bootloader stage 1"; break;
        case AMD_ABL2:                    fileName = "AGESA bootloader stage 2"; break;
        case AMD_ABL3:                    fileName = "AGESA bootloader stage 3"; break;
        case AMD_ABL4:                    fileName = "AGESA bootloader stage 4"; break;
        case AMD_ABL5:                    fileName = "AGESA bootloader stage 5"; break;
        case AMD_ABL6:                    fileName = "AGESA bootloader stage 6"; break;
        case AMD_ABL7:                    fileName = "AGESA bootloader stage 7"; break;
        case AMD_SEV_DATA:                fileName = "SEV data"; break;
        case AMD_SEV_CODE:                fileName = "SEV code"; break;
        case AMD_FW_PSP_WHITELIST:        fileName = "PSP whitelist"; break;
        case AMD_VBIOS_BTLOADER:          fileName = "Video BIOS bootloader"; break;
        case AMD_FW_WLAN_UMAC:            fileName = "WLAN UMAC firmware"; break;
        case AMD_FW_WLAN_IMAC:            fileName = "WLAN IMAC firmware"; break;
        case AMD_FW_WLAN_BT:              fileName = "WLAN Bluetooth firmware"; break;
        case AMD_FW_L2_PTR:               fileName = "PSP L2 directory"; break;
        case AMD_FW_IMC:                  fileName = "IMC firmware"; break;
        case AMD_FW_DXIO:                 fileName = "DXIO firmware"; break;
        case AMD_FW_DXIO_PHY_SRAM_PUBKEY: fileName = "DXIO PHY SRAM firmware public key"; break;
        case AMD_FW_USB_PHY:              fileName = "USB PHY firmware"; break;
        case AMD_FW_TOS_SEC_POLICY:       fileName = "TOS security policy"; break;
        case AMD_EFS_BACKUP:              fileName = "EFS backup"; break;
        case AMD_FW_DRTM_TA:              fileName = "DRTM trusted application"; break;
        case AMD_FW_RECOVERYAB_A:         fileName = "PSP L2A directory"; break;
        case AMD_FW_RECOVERYAB_B:         fileName = "PSP L2B directory"; break;
        case AMD_FW_BIOS_TABLE:           fileName = "BIOS L2 A/B directory"; break;
        case AMD_FW_PREMIUM_SEC_POLICY:   fileName = "Premium chipset security policy"; break;
        case AMD_FW_PREMIUM_DEBUG_UNLOCK: fileName = "Premium chipset debug unlock"; break;
        case AMD_FW_PMU_PUBKEY:           fileName = "PMU public key"; break;
        case AMD_FW_UMC:                  fileName = "UMC firmware"; break;
        case AMD_FW_KEYDB_BL:             fileName = "Bootloader key database"; break;
        case AMD_FW_KEYDB_TOS:            fileName = "TOS key database"; break;
        case AMD_FW_PSP_VERSTAGE:         fileName = "PSP verstage firmware"; break;
        case AMD_FW_VERSTAGE_SIG:         fileName = "Verstage signature"; break;
        case AMD_RPMC_NVRAM:              fileName = "Replay-protected NVRAM"; break;
        case AMD_FW_SPL:                  fileName = "Bootloader SPL table"; break;
        case AMD_FW_TOS_SPL:              fileName = "TOS SPL table"; break;
        case AMD_FW_BL_CVIP_TABLE:        fileName = "Bootloader CVIP table"; break;
        case AMD_FW_DMCU_ERAM:            fileName = "Embedded RAM display MCU"; break;
        case AMD_FW_DMCU_ISR:             fileName = "ISR display MCU"; break;
        case AMD_FW_MSMU:                 fileName = "Management SMU microcode"; break;
        case AMD_FW_MSMU2:                fileName = "Management SMU microcode 2"; break;
        case AMD_FW_SPIROM_CFG:           fileName = "SPI ROM configuration"; break;
        case AMD_FW_MPIO:                 fileName = "MPIO firmware"; break;
        case AMD_FW_DF_TOPOLOGY:          fileName = "Data fabric topology"; break;
        // TPM lite on families 17h and 19h, AMD_FW_PSP_SMUSCS "PSP SMU SCS" on families 15h and 16h
        case AMD_FW_TPMLITE:                fileName = "TPM lite"; break;
        case AMD_FW_PSP_RAS_DRIVER:         fileName = "RAS driver"; break;
        case AMD_FW_PSP_RAS_TA:             fileName = "RAS trusted application"; break;
        case AMD_FW_PSP_FHP_DRIVER:         fileName = "FHP driver"; break;
        case AMD_FW_PSP_SPDM_DRIVER:        fileName = "SPDM driver"; break;
        case AMD_FW_PSP_DPE_DRIVER:         fileName = "DPE driver"; break;
        case AMD_FW_PSP_PRE_MEM_DRIVER:     fileName = "Pre-memory driver"; break;
        case AMD_FW_PSP_MP_RAS_DRIVER:      fileName = "MP RAS driver"; break;
        case AMD_FW_PSP_POST_MEM_DRIVER:    fileName = "Post-memory driver"; break;
        case AMD_FW_DMCUB:                  fileName = "Display MCU-B firmware"; break;
        case AMD_FW_DMCUB_DATA:             fileName = "Display MCU-B data"; break;
        case AMD_FW_PSP_BOOTLOADER_AB:      fileName = "PSP recovery A/B bootloader"; break;
        case AMD_FW_PSP_PLATFORM_DRIVER:    fileName = "PSP platform driver"; break;
        case AMD_FW_SOFT_FUSING:            fileName = "Soft fusing binary"; break;
        case AMD_RIB:                       fileName = "Register initialization binary"; break;
        case AMD_FW_OEM_SYS_TA:             fileName = "OEM system trusted application"; break;
        case AMD_FW_OEM_SYS_TA_KEY:         fileName = "OEM system TA signing key"; break;
        case AMD_FW_OEM_IKEK:               fileName = "OEM iKEK"; break;
        case AMD_FW_OEM_TKEK:               fileName = "OEM tKEK"; break;
        case AMD_FW_AMF_SRAM:               fileName = "AMF SRAM"; break;
        case AMD_FW_AMF_DRAM:               fileName = "AMF DRAM"; break;
        case AMD_FW_MFD_MPM:                fileName = "MFD MPM"; break;
        case AMD_FW_AMF_WLAN:               fileName = "AMF WLAN"; break;
        case AMD_FW_AMF_MFD:                fileName = "AMF MFD"; break;
        case AMD_FW_USB4_PHY:               fileName = "USB4 PHY firmware"; break;
        case AMD_FW_FIPS_MODULE:            fileName = "FIPS certification module"; break;
        case AMD_FW_MPDMA_TF:               fileName = "MPDMA TF firmware"; break;
        case AMD_TA_IKEK:                   fileName = "TA iKEK"; break;
        case AMD_FW_PSP_SFDR:               fileName = "Security firmware data recorder"; break;
        case AMD_FW_OFFCHIP_USB4:           fileName = "Off-chip USB4 firmware"; break;
        case AMD_FW_MPCCX:                  fileName = "MPCCX"; break;
        case AMD_FW_GMI3_PHY:               fileName = "GMI3 PHY"; break;
        case AMD_FW_MPDMA_PM:               fileName = "MPDMA page migration firmware"; break;
        case AMD_FW_PROM21:                 fileName = "PROM21 firmware"; break;
        case AMD_FW_LSDMA:                  fileName = "LSDMA"; break;
        case AMD_FW_C20_MP:                 fileName = "C20 MP"; break;
        case AMD_FW_NPU:                    fileName = "NPU firmware"; break;
        case AMD_FW_SFFS_PUBKEY:            fileName = "AMD SFFS public key"; break;
        case AMD_FW_FCFG_TABLE:             fileName = "Factory configuration"; break;
        case AMD_FW_PMF:                    fileName = "PMF binary"; break;
        case AMD_FW_MINIMSMU:               fileName = "Mini-SMU"; break;
        case AMD_FW_GFXIMU_0:               fileName = "GFX IMU 0"; break;
        case AMD_FW_GFXIMU_1:               fileName = "GFX IMU 1"; break;
        case AMD_FW_SRAM_FW_EXT:            fileName = "SRAM firmware extension"; break;
        case AMD_FW_SFDR_DATA:              fileName = "Security firmware data recorder data"; break;
        case AMD_FW_TOS_WL_BIN:             fileName = "TOS whitelist"; break;
        case AMD_FW_S3IMG:                  fileName = "S3 image"; break;
        case AMD_FW_UMSMU:                  fileName = "Unified management SMU"; break;
        case AMD_FW_USB_NATIVE_DP:          fileName = "USB native DisplayPort"; break;
        case AMD_FW_USBDP:                  fileName = "USB DisplayPort"; break;
        case AMD_FW_USBSS:                  fileName = "USB SuperSpeed"; break;
        case AMD_FW_USB4:                   fileName = "USB4"; break;
        case AMD_FW_OFFCHIP_XHCI_SATA_PCIE: fileName = "Off-chip xHCI, SATA and PCIe firmware"; break;
        case AMD_FW_ASP_LIBSEC:             fileName = "ASP security library"; break;
        case AMD_FW_ART_FMC:                fileName = "ART FMC image"; break;
        case AMD_FW_ART_RUNTIME:            fileName = "ART runtime firmware"; break;
        case AMD_FW_ART_KEYDB:              fileName = "ART key database"; break;
        case AMD_FW_ASP_LIBROM_OVERLAY:     fileName = "ASP ROM library overlay firmware"; break;
        case AMD_FW_MPM_CONTEXT:            fileName = "MPM context"; break;
        // Unknown type
        default: fileName = usprintf("unknown"); break;
    }

    return fileName;
}

UString FfsParser::biosFileName(const UINT8 type)
{
    UString fileName;

    switch (type) {
        case AMD_BIOS_RTM_PUBKEY:     fileName = "BIOS RTM public key"; break;
        case AMD_BIOS_RTM_PUBKEY2:    fileName = "BIOS RTM public key 2"; break;
        case AMD_BIOS_SIG:            fileName = "BIOS signature"; break;
        case AMD_BIOS_HW_IPCFG:       fileName = "HW IP configuration"; break;
        case AMD_BIOS_APCB:           fileName = "AMD Platform Configuration Block"; break;
        case AMD_BIOS_APOB:           fileName = "AMD Platform Override Block"; break;
        case AMD_BIOS_BIN:            fileName = "BIOS binary"; break;
        case AMD_BIOS_APOB_NV:        fileName = "APOB non-volatile"; break;
        case AMD_BIOS_PMUI:           fileName = "PMU firmware"; break;
        case AMD_BIOS_PMUD:           fileName = "PMU data"; break;
        case AMD_BIOS_UCODE:          fileName = "CPU microcode patch"; break;
        case AMD_BIOS_CORE_MCE_DATA:  fileName = "Core MCE data"; break;
        case AMD_BIOS_APCB_BK:        fileName = "APCB backup"; break;
        case AMD_BIOS_EARLY_VGA:      fileName = "Early video BIOS"; break;
        case AMD_BIOS_MP2_CFG:        fileName = "MP2 configuration"; break;
        case AMD_BIOS_PSP_SHARED_MEM: fileName = "PSP shared memory descriptor"; break;
        case AMD_BIOS_NV_ST:          fileName = "BIOS NV storage"; break;
        case AMD_BIOS_DEBUG_UNIT:     fileName = "Debug unit"; break;
        case AMD_BIOS_OEM_LOGO:       fileName = "OEM logo image"; break;
        case AMD_BIOS_L2_PTR:         fileName = "BIOS L2 directory"; break;
        case AMD_BIOS_DDRPHY_PCU:     fileName = "DDR PHY PCU firmware"; break;
        case AMD_BIOS_MP_RAS_TA:      fileName = "MP RAS trusted application"; break;
        case AMD_BIOS_OC_PROFILE:     fileName = "Overclocking sweet spot profile"; break;
        // Unknown type
        default: fileName = usprintf("unknown"); break;
    }

    return fileName;
}

// Where an offset in the AMD image around an item is. Data unpacked from another item has no base
UString FfsParser::pspPlaceInfo(const UModelIndex & index, const UINT32 offset) const
{
    return model->compressed(imageIndex(index)) ? usprintf("offset: %Xh\n", offset)
                                                : usprintf("base: %Xh\n", offsetToBase(index, offset));
}

// The same for a location in a directory. A copy of the end of a ROM lacks files its directories name
UString FfsParser::pspLocationInfo(const UModelIndex & index, const UINT32 offset) const
{
    if (offset < UINT32_MAX)
        return pspPlaceInfo(index, offset);
    return imageState.amd.missingStart ? "not in this part of the flash\n" : "invalid\n";
}

UINT32 FfsParser::pspDirectoryOffset(const UByteArray & amdImage, const UINT32 address)
{
    AMD_ADDRESS_ADDRESSMODE location;
    location.raw = address;
    return pspFileOffset(amdImage, 0, 0, AMD_ADDR_PHYSICAL, sizeof(UINT32), location);
}

// Resolves the location of a directory entry: the mode of its directory applies, unless it is relative to the
// directory or slot, then the entry's does. A flash offset of FF000000h or more is physical. Physical addresses
// are masked to the ROM size, or to 16 MB above FF000000h in a 32 MB ROM, in the half that holds the directory. A
// slot starts at the PSP directory of an A/B recovery partition, the AMD tool takes 0 outside of one.
UINT32 FfsParser::pspFileOffset(const UByteArray & amdImage, const UINT32 dirOffset, const UINT32 slotBase,
                                const UINT8 dirMode, const UINT32 size, const AMD_ADDRESS_ADDRESSMODE & location)
{
    // Since we are operating on the BIOS/bank image, the result is an offset from its start.
    // The top 2 bits of the location are the address mode of the entry. The low 32 bits are the address, only a
    // physical one can be past 4 GB.
    // The size isn't checked here: pointers to ISH tables have none,
    // and files without one are skipped later
    const UINT32 address = (UINT32)location.raw;
    const UINT8 entryMode = (UINT8)(location.raw >> 62);
    UINT8 mode = dirMode;
    if (mode == AMD_ADDR_REL_TABLE || mode == AMD_ADDR_REL_SLOT)
        mode = entryMode;
    // No flash is large enough to hold an offset of FF000000h or more, so such an address is physical, whatever
    // mode the directory or the entry gives
    if (mode == AMD_ADDR_REL_BIOS && address >= 0xFF000000)
        mode = AMD_ADDR_PHYSICAL;

    UINT64 addr;
    switch (mode) {
        case AMD_ADDR_PHYSICAL:
            // How a flash over 32 MB maps addresses past 4 GB or in its other 16 MB windows isn't known
            if (amdImage.size() <= 2 * AMD_FLASH_WINDOW_SIZE) {
                const UINT32 flashOffset = dirOffset + imageState.amd.missingStart;
                addr = amdPhysicalOffset(location.raw & AMD_ADDRESS_MASK, imageState.amd.romSize,
                                         flashOffset - flashOffset % AMD_FLASH_WINDOW_SIZE);
            }
            else {
                addr = amdPhysicalOffset(address, imageState.amd.romSize);
            }
            break;
        case AMD_ADDR_REL_BIOS:  addr = address; break;
        case AMD_ADDR_REL_TABLE: addr = (UINT64)dirOffset + address; break;
        default:                 // relative to the slot
            addr = (UINT64)slotBase + address;
            break;
    }
    // Both count from the start of the ROM, which isn't there in a copy of its end
    if (mode == AMD_ADDR_PHYSICAL || mode == AMD_ADDR_REL_BIOS) {
        if (addr < imageState.amd.missingStart)
            return UINT32_MAX;
        addr -= imageState.amd.missingStart;
    }

    if (size != UINT32_MAX && imageState.amd.maxOffset < addr + size)
        imageState.amd.maxOffset = addr + size;

    if (addr >= (UINT64)amdImage.size()) {
        imageState.amd.outOfRange++;
        return UINT32_MAX;
    }

    return (UINT32)addr;
}

USTATUS FfsParser::decompressBios(const UByteArray & fileImage, UByteArray & decompressed)
{
    USTATUS result;

    if (fileImage.size() < 256) {
        return U_BUFFER_TOO_SMALL;
    }
    result = zlibDecompress(fileImage.mid(256, fileImage.size() - 256), decompressed);
    if (result) {
        return result;
    }

    return U_SUCCESS;
}

// Whether a dword is the cookie of a PSP, BIOS or combo directory table, which image slot headers don't have
static bool isAmdDirectoryCookie(const UINT32 cookie)
{
    return cookie == AMD_PSP_DIRECTORY_HEADER_SIGNATURE
        || cookie == AMD_PSPL2_DIRECTORY_HEADER_SIGNATURE
        || cookie == AMD_BIOS_HEADER_SIGNATURE
        || cookie == AMD_BHDL2_HEADER_SIGNATURE
        || cookie == AMD_PSP_COMBO_DIRECTORY_HEADER_SIGNATURE
        || cookie == AMD_PSP_BHD2_DIRECTORY_HEADER_SIGNATURE;
}

// Whether an image slot header with a checksum that holds is at the offset
static bool isAmdSlotHeader(const UByteArray & amdImage, const UINT32 offset)
{
    AMD_ISH_DIRECTORY_TABLE tbl;
    if (!ByteReader(amdImage).read(offset, tbl))
        return false;
    const UINT32 checksumOffset =
        offsetof(AMD_ISH_DIRECTORY_TABLE, Checksum) + sizeof(AMD_ISH_DIRECTORY_TABLE::Checksum);
    // Erased bytes and zeros have the checksum FFFFFFFFh, the value an erased checksum field holds too
    return tbl.Checksum != 0xFFFFFFFF
        && fletcher32(amdImage.mid(offset + checksumOffset, sizeof(AMD_ISH_DIRECTORY_TABLE) - checksumOffset))
        == tbl.Checksum;
}

USTATUS FfsParser::pspParseISHDirectory(const UByteArray & amdImage, const UINT32 offset,
                                        const UModelIndex & parent, UModelIndex & index, const bool probe)
{
    // Parse ISH table
    const ByteReader reader(amdImage);
    AMD_ISH_DIRECTORY_TABLE tbl;
    if (!reader.read(offset, tbl))
        return U_BUFFER_TOO_SMALL;
    const UINT32 length = sizeof(AMD_ISH_DIRECTORY_TABLE);

    // Checksum starts right after checksum field
    const UINT32 checksumOffset = offsetof(AMD_ISH_DIRECTORY_TABLE, Checksum)
        + sizeof(AMD_ISH_DIRECTORY_TABLE::Checksum); // Start after checksum field
    UByteArray data = amdImage.mid(offset + checksumOffset, length - checksumOffset);
    const UINT32 checksum = fletcher32(data);
    if (checksum != tbl.Checksum) {
        if (!probe)
            msgError(PspMessages::IshChecksumInvalid,
                     usprintf("ISH directory table at offset %Xh checksum is invalid", offset), parent);
    }

    // A physical address always lands in the ROM, so with an invalid checksum only a PSP directory at the
    // L2 location shows that these bytes are an ISH table
    const UINT32 dirOffset = pspDirectoryOffset(amdImage, tbl.L2Address);
    UINT32 dirCookie = 0;
    if (dirOffset < UINT32_MAX)
        (void)reader.read(dirOffset, dirCookie);
    if (checksum != tbl.Checksum
        && dirCookie != AMD_PSP_DIRECTORY_HEADER_SIGNATURE
        && dirCookie != AMD_PSPL2_DIRECTORY_HEADER_SIGNATURE) {
        if (!probe)
            msgWarning(PspMessages::IshTargetUnknown, usprintf("Unknown directory table at offset %Xh", offset),
                       parent);
        return U_INVALID_PARAMETER;
    }

    // Add ISH directory image tree item
    USTATUS result;
    if (!probe) {
        const UString dirName = "ISH directory table";
        const UString baseInfo = pspLocationInfo(parent, dirOffset);
        UString details = usprintf("Checksum: %08Xh, ", tbl.Checksum)
            + (checksum == tbl.Checksum ? "valid\n" : usprintf("invalid, should be %08Xh\n", checksum))
            + usprintf("PSP L2 location: %Xh, ", tbl.L2Address)
            + baseInfo;
        details += usprintf("Boot priority: %08Xh%s\nSlot max size: %Xh (%u)\nPSP ID: %08Xh\n", tbl.BootPriority,
                            tbl.BootPriority == 0xFFFFFFFF ? " (primary)"
                                : tbl.BootPriority == 1    ? " (secondary)"
                                                           : "",
                            tbl.SlotMaxSize, tbl.SlotMaxSize, tbl.PspId);
        result = insertByRange(offset, Types::DirectoryTable, Subtypes::ISHDirectory, dirName, UString(), details,
                               0, length, 0, parent, index);
        if (result != U_SUCCESS && result != U_DIR_ALREADY_EXIST)
            return result;
        // Once the table is in the tree the entry is named after it, the caller names it only on a failure
        if (model->type(parent) == Types::DirectoryTableEntry)
            model->setName(parent, model->name(parent) + dirName);
        if (result == U_DIR_ALREADY_EXIST)
            return U_SUCCESS;
    }

    if (dirOffset < UINT32_MAX) {
        // Add PSP L2 directory tree item, a failure is reported here and the ISH table stays as parsed
        UModelIndex childIndex;
        result = pspParseDirectory(amdImage, dirOffset, Subtypes::PSPDirectory, index, childIndex, probe);
        if (result != U_SUCCESS) {
            if (!probe)
                msgError(PspMessages::IshDirectoryFailed,
                         UString("Failed to parse PSP directory table pointed to by ISH directory table"), index);
        }
    }
    else if (!probe && !imageState.amd.missingStart) {
        msgError(PspMessages::IshDirectoryOutsideImage,
                 usprintf("PSP directory table location (%Xh) is invalid", tbl.L2Address), parent);
    }

    return U_SUCCESS;
}

USTATUS FfsParser::pspParseComboEntries(const UByteArray & amdImage, const UINT32 offset, const UINT32 headerSize,
                                        const UINT32 numEntries, const UModelIndex & parent, const bool probe)
{
    const Subtypes::DirectorySubtypes type = Subtypes::ComboDirectory;

    const ByteReader reader(amdImage);
    for (UINT32 i = 0; i < numEntries; i++) {
        USTATUS result = U_ELEMENTS_NOT_FOUND;
        const UINT32 entryOffset = offset + headerSize + i * sizeof(AMD_PSP_COMBO_ENTRY);
        AMD_PSP_COMBO_ENTRY e;
        if (!reader.read(entryOffset, e))
            break;

        // Add PSP table entry image tree item
        UString entryText;
        UModelIndex childIndex;
        const UINT32 dirOffset = pspDirectoryOffset(amdImage, e.L2Address);
        if (!probe) {
            const UString baseInfo = pspLocationInfo(parent, dirOffset);
            const UString entryInfo = usprintf("ID select: %08Xh (by %sId)\nID: %08Xh\nL2 location: %Xh, ",
                                               e.IdSel, e.IdSel ? "Family" : "Psp", e.Id, e.L2Address)
                + baseInfo;
            entryText = usprintf("%sId %08Xh", e.IdSel == 0 ? "Psp" : "Family", e.Id);
            childIndex = model->addItem(entryOffset - offset, Types::DirectoryTableEntry, type,
                                        usprintf("%u - ", i + 1), entryText, entryInfo, UByteArray(),
                                        amdImage.mid(entryOffset, sizeof(AMD_PSP_COMBO_ENTRY)), UByteArray(),
                                        Fixed, parent);
        }
        UModelIndex entryIndex = childIndex;
        if (dirOffset < UINT32_MAX) {
            result = pspParseDirectory(amdImage, dirOffset, Subtypes::AnyDirectory, entryIndex, childIndex, probe);

            if (!probe) {
                if (result != U_SUCCESS)
                    msgError(
                        PspMessages::ComboDirectoryFailed,
                        usprintf("Failed to parse directory table pointed to by Combo directory table (entry %u)",
                                 i + 1),
                        entryIndex);
                else {
                    UString itemText = model->text(childIndex);
                    model->setText(childIndex, itemText.isEmpty() ? entryText : itemText + ", " + entryText);
                }
            }
        }
        else if (!probe && !imageState.amd.missingStart) {
            msgError(
                PspMessages::ComboDirectoryOutsideImage,
                usprintf(
                    "Directory table location (%Xh) pointed to by Combo directory table (entry %u) is invalid",
                    offset, i + 1),
                entryIndex);
        }
        if (result != U_SUCCESS)
            if (!probe)
                model->setName(entryIndex, model->name(entryIndex) + ": unknown directory table");
    }
    return U_SUCCESS;
}

// Whether size bytes at offset hold a PCI expansion ROM image of a display controller, such as a video BIOS
static bool isVideoRom(const UByteArray & data, const UINT32 offset, const UINT32 size)
{
    const ByteReader reader(data);
    UINT16 romSignature = 0;
    UINT16 pcirOffset = 0;
    UINT32 pcirSignature = 0;
    UINT8 baseClass = 0;
    return size >= PCI_EXPANSION_ROM_PCIR_OFFSET + sizeof(pcirOffset)
        && reader.read(offset, romSignature)
        && romSignature == PCI_EXPANSION_ROM_SIGNATURE
        && reader.read((UINT64)offset + PCI_EXPANSION_ROM_PCIR_OFFSET, pcirOffset)
        && (UINT64)pcirOffset + PCI_DATA_STRUCTURE_BASE_CLASS_OFFSET < size
        && reader.read((UINT64)offset + pcirOffset, pcirSignature)
        && pcirSignature == PCI_DATA_STRUCTURE_SIGNATURE
        && reader.read((UINT64)offset + pcirOffset + PCI_DATA_STRUCTURE_BASE_CLASS_OFFSET, baseClass)
        && baseClass == PCI_BASE_CLASS_DISPLAY;
}

// The processor starts at the last 16 bytes of the BIOS binary, which hold a jump, after NOPs or a cache flush
static bool endsInStartupJump(const UByteArray & data, const UINT32 offset, const UINT32 size)
{
    UINT8 vector[16] = { };
    if (size < sizeof(vector) || !ByteReader(data).read((UINT64)offset + size - sizeof(vector), vector))
        return true; // a binary that isn't all there is reported when its file is added
    UINT32 jump = 0;
    if (vector[0] == 0x0F && vector[1] == 0x09)
        jump = 2;
    while (jump < 4 && vector[jump] == 0x90)
        jump++;
    return vector[jump] == 0xE9 || vector[jump] == 0xEA || vector[jump] == 0xEB;
}

USTATUS FfsParser::pspParseBIOSEntries(const UByteArray & amdImage, const UINT32 offset, const UINT32 headerSize,
                                       const UINT32 numEntries, const UModelIndex & parent, const bool probe)
{
    // Entries are located in the address mode of their directory
    const ByteReader reader(amdImage);
    AMD_PSPBIOS_COMMON_HEADER dirHeader;
    if (!reader.read(offset, dirHeader))
        return U_BUFFER_TOO_SMALL;
    const UINT8 dirMode = dirHeader.Version ? dirHeader.v1.AddrMode : dirHeader.AddrMode;
    const Subtypes::DirectorySubtypes type = Subtypes::BIOSDirectory;

    for (UINT32 i = 0; i < numEntries; i++) {
        USTATUS result;
        const UINT32 entryOffset = offset + headerSize + i * sizeof(AMD_BIOS_DIRECTORY_ENTRY);
        AMD_BIOS_DIRECTORY_ENTRY e;
        if (!reader.read(entryOffset, e))
            break;

        UString fileName = biosFileName(e.Type);
        const UINT32 fileOffset =
            pspFileOffset(amdImage, offset, imageState.amd.slotBase, dirMode, e.Size, e.AddressMode);
        // Type 99h has no known name, so an entry of it is named after its file when that is a video BIOS
        if (e.Type == AMD_BIOS_TYPE_99 && fileOffset != UINT32_MAX && isVideoRom(amdImage, fileOffset, e.Size))
            fileName = "Video BIOS";
        // Add BIOS table entry image tree item
        UModelIndex childIndex;
        if (!probe) {
            const UString baseInfo = pspLocationInfo(parent, fileOffset);
            UString entryInfo =
                usprintf("Type: %02Xh\nRegion type: %02Xh\nFlags: %04Xh\n"
                         "  Subprogram: %01Xh\n  Instance: %01Xh\n  ROM ID: %01Xh\n  Reset image: %s\n"
                         "  Copy image: %s\n  Read only: %s\n  Writable: %s\n  Compressed: %s\n"
                         "File size: %Xh (%u)\nFile location: %" PRIX64 "h, ",
                         e.Type, e.RegionType, e.Flags.raw, e.SubProgram, e.Instance, e.RomId,
                         (e.ResetImage) ? "Yes" : "No", (e.CopyImage) ? "Yes" : "No", (e.ReadOnly) ? "Yes" : "No",
                         (e.Writable) ? "Yes" : "No", (e.Compressed) ? "Yes" : "No", e.Size, e.Size, e.Address)
                + baseInfo;
            entryInfo +=
                usprintf("Address mode: %01Xh\nDestination: %" PRIX64 "h\n", (UINT8)e.AddrMode, e.Destination);
            const UString entryText = usprintf("Type %02Xh", e.Type)
                + (e.SubProgram ? usprintf(", Subprogram %Xh", e.SubProgram) : "")
                + (e.Instance ? usprintf(", Instance %01Xh", e.Instance) : "");
            childIndex = model->addItem(entryOffset - offset, Types::DirectoryTableEntry, type,
                                        usprintf("%u - ", i + 1), entryText, entryInfo, UByteArray(),
                                        amdImage.mid(entryOffset, sizeof(AMD_BIOS_DIRECTORY_ENTRY)), UByteArray(),
                                        Fixed, parent);
        }
        const UModelIndex entryIndex = childIndex;

        UString nameTail = fileName
            + ((e.SubProgram != 0 || e.Instance != 0) ? usprintf(" (%X:%01X)", e.SubProgram, e.Instance) : "");
        if (e.Size == UINT32_MAX) {
            // A value entry holds a value in its location field, there is no file
        }
        else if (fileOffset == UINT32_MAX) {
            if (!probe && !imageState.amd.missingStart)
                msgError(PspMessages::BiosFileLocationInvalid,
                         usprintf("Invalid location (%0" PRIX64 "h) or mode (%01Xh) for file: ", e.Address,
                                  (UINT8)e.AddrMode)
                             + fileName,
                         entryIndex);
        }
        else {
            switch (e.Type) {
                case AMD_BIOS_L2_PTR: {
                    // A BIOS L2 directory pointed to by a BIOS directory is not in a slot
                    const UINT32 slotBase = imageState.amd.slotBase;
                    imageState.amd.slotBase = 0;
                    result = pspParseDirectory(amdImage, fileOffset, Subtypes::BIOSDirectory, entryIndex,
                                               childIndex, probe);
                    imageState.amd.slotBase = slotBase;
                    if (result == U_SUCCESS)
                        nameTail.clear();
                    break;
                }
                // BIOS directory regular file
                default:
                    result = U_SUCCESS;
                    // Some images give a wrong address for the BIOS binary, and an item there would cut the volume
                    // it ends in
                    if (e.Type == AMD_BIOS_BIN
                        && e.ResetImage
                        && !e.Compressed
                        && !endsInStartupJump(amdImage, fileOffset, e.Size)) {
                        if (!probe)
                            msgWarning(
                                PspMessages::BiosBinaryMissing,
                                usprintf("No BIOS binary at offset %Xh, the %Xh bytes there don't end in a jump",
                                         fileOffset, e.Size),
                                entryIndex);
                        break;
                    }
                    imageState.amd.files.push_back({ fileOffset, e.Size, model->base(entryIndex), fileName,
                                                     e.Flags.raw, e.Type, (UINT8)e.SubProgram, (UINT8)e.Instance,
                                                     (UINT8)e.RomId, (UINT8)e.Writable, 1, (UINT8)e.ResetImage,
                                                     (UINT8)e.CopyImage, (UINT8)e.ReadOnly, (UINT8)e.Compressed,
                                                     e.RegionType, e.Destination });
                    break;
            }
            if (result != U_SUCCESS) {
                if (!probe)
                    msgError(PspMessages::BiosFileFailed,
                             UString("Failed to parse BIOS directory file: ") + fileName, entryIndex);
            }
        }
        if (!nameTail.isEmpty())
            if (!probe)
                model->setName(entryIndex, model->name(entryIndex) + nameTail);
    }

    return U_SUCCESS;
}

USTATUS FfsParser::pspParsePSPEntries(const UByteArray & amdImage, const UINT32 offset, const UINT32 headerSize,
                                      const UINT32 numEntries, const UModelIndex & parent, const bool probe)
{
    // Entries are located in the address mode of their directory
    const ByteReader reader(amdImage);
    AMD_PSPBIOS_COMMON_HEADER dirHeader;
    if (!reader.read(offset, dirHeader))
        return U_BUFFER_TOO_SMALL;
    const UINT8 dirMode = dirHeader.Version ? dirHeader.v1.AddrMode : dirHeader.AddrMode;
    const Subtypes::DirectorySubtypes type = Subtypes::PSPDirectory;

    for (UINT32 i = 0; i < numEntries; i++) {
        USTATUS result;
        const UINT32 entryOffset = offset + headerSize + i * sizeof(AMD_PSP_DIRECTORY_ENTRY);
        AMD_PSP_DIRECTORY_ENTRY e;
        if (!reader.read(entryOffset, e))
            break;

        const UINT32 fileOffset = pspFileOffset(amdImage, offset, offset, dirMode, e.Size, e.AddressMode);
        UString fileName = pspFileName(e.Type);
        // Older directories keep data for waking from S3 under the type of the SEV driver, which is a signed file
        AMD_PSP_FILE_HEADER fileHeader;
        if (e.Type == AMD_SEV_DRIVER
            && reader.read(fileOffset, fileHeader)
            && fileHeader.Signature != AMD_PSP_FILE_HEADER_SIGNATURE)
            fileName = "S3 NV data";
        // Add PSP table entry image tree item
        UModelIndex childIndex;
        if (!probe) {
            const UString baseInfo = pspLocationInfo(parent, fileOffset);
            UString entryInfo = usprintf("Type: %02Xh\nSubprogram: %02Xh\nFlags: %04Xh\n"
                                         "  Instance: %01Xh\n  ROM ID: %01Xh\n  Writable: %s\n"
                                         "File size: %Xh (%u)\nFile location: %" PRIX64 "h, ",
                                         e.Type, e.SubProgram, e.Flags.raw, e.Instance, e.RomId,
                                         (e.Writable) ? "Yes" : "No", e.Size, e.Size, e.Address)
                + baseInfo;
            entryInfo += usprintf("Address mode: %01Xh\n", (UINT8)e.AddrMode);
            const UString entryText = usprintf("Type %02Xh", e.Type)
                + (e.SubProgram ? usprintf(", Subprogram %Xh", e.SubProgram) : "")
                + (e.Instance ? usprintf(", Instance %01Xh", e.Instance) : "");
            childIndex = model->addItem(entryOffset - offset, Types::DirectoryTableEntry, type,
                                        usprintf("%u - ", i + 1), entryText, entryInfo, UByteArray(),
                                        amdImage.mid(entryOffset, sizeof(AMD_PSP_DIRECTORY_ENTRY)), UByteArray(),
                                        Fixed, parent);
        }
        const UModelIndex entryIndex = childIndex;

        UString nameTail = fileName
            + ((e.SubProgram != 0 || e.Instance != 0) ? usprintf(" (%X:%01X)", e.SubProgram, e.Instance) : "");
        if (e.Type == AMD_PSP_FUSE_CHAIN || e.Size == UINT32_MAX) {
            // The soft fuse chain and other value entries hold a value in their location field, there is no file
        }
        else if (fileOffset == UINT32_MAX) {
            if (!probe && !imageState.amd.missingStart)
                msgError(PspMessages::PspFileLocationInvalid,
                         usprintf("Invalid location (%0" PRIX64 "h) or mode (%01Xh) for file: ", e.Address,
                                  (UINT8)e.AddrMode)
                             + fileName,
                         entryIndex);
        }
        else {
            switch (e.Type) {
                // Special files - tables
                case AMD_FW_L2_PTR:
                case AMD_FW_RECOVERYAB_A:
                case AMD_FW_RECOVERYAB_B: {
                    // A recovery slot entry leads to a PSP directory or to an ISH table, which has no cookie
                    UINT32 cookie = 0;
                    (void)reader.read(fileOffset, cookie);
                    if (e.Type == AMD_FW_L2_PTR || isAmdDirectoryCookie(cookie))
                        result = pspParseDirectory(amdImage, fileOffset, Subtypes::PSPDirectory, entryIndex,
                                                   childIndex, probe);
                    else
                        result = pspParseISHDirectory(amdImage, fileOffset, entryIndex, childIndex, probe);
                    if (result == U_SUCCESS)
                        nameTail.clear();
                    break;
                }
                case AMD_FW_BIOS_TABLE: {
                    // The BIOS directory of an A/B recovery slot is located from the PSP directory of the slot
                    const UINT32 slotBase = imageState.amd.slotBase;
                    imageState.amd.slotBase = offset;
                    result = pspParseDirectory(amdImage, fileOffset, Subtypes::BIOSDirectory, entryIndex,
                                               childIndex, probe);
                    imageState.amd.slotBase = slotBase;
                    if (result == U_SUCCESS)
                        nameTail.clear();
                    break;
                }
                // PSP directory regular file
                default:
                    result = U_SUCCESS;
                    // A directory can name a copy of the structure where other firmware has been put since
                    if (e.Type == AMD_FW_EMBEDDED_FW_STRUCT && e.Size == AMD_EMBEDDED_FIRMWARE_COPY_SIZE) {
                        UINT32 signature = 0;
                        (void)reader.read(fileOffset, signature);
                        if (signature != AMD_EMBEDDED_FIRMWARE_SIGNATURE && signature != 0xFFFFFFFF) {
                            if (!probe)
                                msgWarning(
                                    PspMessages::EmbeddedFirmwareMissing,
                                    usprintf("No embedded firmware structure at offset %Xh, other data is there",
                                             fileOffset),
                                    entryIndex);
                            break;
                        }
                    }
                    imageState.amd.files.push_back({ fileOffset, e.Size, model->base(entryIndex), fileName,
                                                     e.Flags.raw, e.Type, (UINT8)e.SubProgram, (UINT8)e.Instance,
                                                     (UINT8)e.RomId, (UINT8)e.Writable, 0, 0, 0, 0, 0, 0, 0 });
                    break;
            }
            if (result != U_SUCCESS) {
                if (!probe)
                    msgError(PspMessages::PspFileFailed,
                             UString("Failed to parse PSP directory file: ") + fileName, entryIndex);
            }
        }
        if (!nameTail.isEmpty())
            if (!probe)
                model->setName(entryIndex, model->name(entryIndex) + nameTail);
    }

    return U_SUCCESS;
}

// Decodes any supported PSP table found at the specified offset
USTATUS FfsParser::pspParseDirectory(const UByteArray & amdImage, const UINT32 offset,
                                     const Subtypes::DirectorySubtypes expected, const UModelIndex & parent,
                                     UModelIndex & index, const bool probe)
{
    Subtypes::DirectorySubtypes type;
    Subtypes::DirectoryRegionSubtypes subtype;
    UString typeName;

    if (offset % 16) {
        if (!probe)
            msgError(PspMessages::DirectoryOffsetInvalid,
                     usprintf("Invalid offset %Xh of a directory table", offset), parent);
        return U_INVALID_PARAMETER;
    }

    if ((UINT64)offset + sizeof(UINT32) > (UINT64)amdImage.size()) {
        if (!probe)
            msgError(PspMessages::DirectoryOutsideImage,
                     usprintf("Directory table at offset %Xh is outside of the image", offset), parent);
        return U_BUFFER_TOO_SMALL;
    }

    if (imageState.amd.directoryDepth >= AMD_MAX_NESTING_LEVEL) {
        if (!probe)
            msgWarning(PspMessages::DirectoryNestedTooDeep,
                       usprintf("Directory table at offset %Xh is nested more than %d levels deep, skipped",
                                offset, AMD_MAX_NESTING_LEVEL),
                       parent);
        return U_INVALID_PARAMETER;
    }

    const ByteReader reader(amdImage);
    UINT32 cookie = 0;
    (void)reader.read(offset, cookie);
    switch (cookie) {
        case AMD_PSP_DIRECTORY_HEADER_SIGNATURE:
            type = Subtypes::PSPDirectory;
            subtype = Subtypes::PspL1DirectoryRegion;
            typeName = "PSP";
            break;
        case AMD_PSPL2_DIRECTORY_HEADER_SIGNATURE:
            type = Subtypes::PSPDirectory;
            subtype = Subtypes::PspL2DirectoryRegion;
            typeName = "PSP L2";
            break;
        case AMD_BIOS_HEADER_SIGNATURE:
            type = Subtypes::BIOSDirectory;
            subtype = Subtypes::BiosL1DirectoryRegion;
            typeName = "BIOS";
            break;
        case AMD_BHDL2_HEADER_SIGNATURE:
            type = Subtypes::BIOSDirectory;
            subtype = Subtypes::BiosL2DirectoryRegion;
            typeName = "BIOS L2";
            break;
        case AMD_PSP_COMBO_DIRECTORY_HEADER_SIGNATURE:
            type = Subtypes::ComboDirectory;
            subtype = Subtypes::PspL1DirectoryRegion;
            typeName = "PSP Combo";
            break;
        case AMD_PSP_BHD2_DIRECTORY_HEADER_SIGNATURE:
            type = Subtypes::ComboDirectory;
            subtype = Subtypes::BiosL1DirectoryRegion;
            typeName = "BIOS Combo";
            break;
        case 0:
        case 0xFFFFFFFF:
            if (!probe)
                msgInfo(PspMessages::DirectoryMissing,
                        usprintf("There is no directory table at offset %Xh", offset), parent);
            return U_UNKNOWN_ITEM_TYPE;
        default:
            if (!probe)
                msgWarning(
                    PspMessages::CookieUnsupported,
                    usprintf("Directory table header at offset %Xh has unsupported cookie %08Xh", offset, cookie),
                    parent);
            return U_UNKNOWN_ITEM_TYPE;
    }

    switch (expected) {
        case Subtypes::PSPDirectory:
        case Subtypes::BIOSDirectory:
        case Subtypes::ComboDirectory:
            if (expected != type) {
                if (!probe)
                    msgError(PspMessages::HeaderUnexpected,
                             typeName + usprintf(" directory table header is unexpected here"), parent);
                return U_INVALID_IMAGE;
            }
            break;
        default: // some other type - process any directory
            break;
    }

    // The fixed part of the header has to be in the image before its fields tell how large all of it is
    const UINT32 fixedHeaderSize = type == Subtypes::ComboDirectory ? sizeof(AMD_PSP_COMBO_DIRECTORY_HEADER)
                                                                    : sizeof(AMD_PSPBIOS_COMMON_HEADER);
    if (!reader.fits(offset, fixedHeaderSize)) {
        if (!probe)
            msgError(PspMessages::FixedHeaderOutsideImage,
                     typeName + usprintf(" directory table header at offset %Xh is not within the image", offset),
                     parent);
        return U_BUFFER_TOO_SMALL;
    }

    USTATUS result;
    UINT32 spiEraseBlockSize = 0;
    UINT32 headerSize, tableSize, regionSize, numEntries;
    UINT64 tableSize64;
    bool additionalInfoValid = true;
    bool additionalInfoKnown = true;
    switch (type) {
        case Subtypes::PSPDirectory:
        case Subtypes::BIOSDirectory: {
            AMD_PSPBIOS_COMMON_HEADER hdr;
            (void)reader.read(offset, hdr);
            spiEraseBlockSize = 4096 << (hdr.Version ? hdr.v1.SpiBlockSize : hdr.SpiBlockSize);
            additionalInfoValid = spiEraseBlockSize < (UINT32)amdImage.size() / 2;
            // The oldest directories have bit 31 set too, but their other fields aren't those of version 1: read
            // as such, they give regions far larger than the directory. Only those have an address mode of 0
            additionalInfoKnown = hdr.Version == 0 || hdr.v1.AddrMode != 0;
            // A version 1 header is 16 bytes too: tables whose bits 23:20 hold 2, 3 or 15 have their entries and
            // checksummed data right after those 16 bytes, so those bits don't give the header size
            headerSize = sizeof(AMD_PSPBIOS_COMMON_HEADER);
            numEntries = hdr.NumEntries;
            tableSize64 = headerSize
                + (UINT64)numEntries
                    * (type == Subtypes::PSPDirectory ? sizeof(AMD_PSP_DIRECTORY_ENTRY)
                                                      : sizeof(AMD_BIOS_DIRECTORY_ENTRY));
            regionSize = additionalInfoValid && additionalInfoKnown
                ? ((hdr.Version ? hdr.v1.DirSize : hdr.DirSize) << 12)
                : 0;
            break;
        }
        default: {
            AMD_PSP_COMBO_DIRECTORY_HEADER hdr;
            (void)reader.read(offset, hdr);
            headerSize = sizeof(AMD_PSP_COMBO_DIRECTORY_HEADER);
            numEntries = hdr.NumEntries;
            tableSize64 = headerSize + (UINT64)numEntries * sizeof(AMD_PSP_COMBO_ENTRY);
            regionSize = 0; // Combo table does not have a region
            break;
        }
    }

    // Full header is part of image? Sizes come from the image, so they are checked in 64 bits.
    if ((UINT64)offset + headerSize > (UINT64)amdImage.size()) {
        if (!probe)
            msgError(PspMessages::HeaderOutsideImage,
                     typeName + usprintf(" directory table header at offset %Xh is not within the image", offset),
                     parent);
        return U_BUFFER_TOO_SMALL;
    }

    // Full table is part of image?
    if ((UINT64)offset + tableSize64 > (UINT64)amdImage.size()) {
        if (!probe)
            msgError(PspMessages::TableOutsideImage,
                     typeName + usprintf(" directory table at offset %Xh is not within the image", offset),
                     parent);
        return U_BUFFER_TOO_SMALL;
    }
    tableSize = (UINT32)tableSize64;

    // Validate table checksum ASAP
    AMD_COMMON_HEADER commonHeader;
    (void)reader.read(offset, commonHeader);
    const UINT32 checksum = commonHeader.Checksum;
    const UINT32 checksumOffset =
        offsetof(AMD_COMMON_HEADER, Checksum) + sizeof(AMD_COMMON_HEADER::Checksum); // Start after checksum field
    const UINT32 calcChecksum = fletcher32(amdImage.mid(offset + checksumOffset, tableSize - checksumOffset));
    UINT64 crc = ((UINT64)calcChecksum << 32) + checksum;
    if (calcChecksum != checksum) {
        if (!probe)
            msgError(PspMessages::TableChecksumInvalid,
                     typeName + usprintf(" directory table at offset %Xh checksum is invalid", offset), parent);
        // don't fail here because somebody may want to fix the checksum
    }

    // Validate table region size
    if (regionSize < tableSize)
        regionSize = tableSize;
    if ((UINT64)offset + regionSize > (UINT64)amdImage.size()) {
        if (!probe)
            msgError(PspMessages::RegionOutsideImage,
                     typeName + usprintf(" directory region at offset %Xh is not fully within the image", offset),
                     parent);
        regionSize = (UINT32)amdImage.size() - offset;
        // shall we exit with an error here?
    }

    // A region size from the image can cover the start of a volume after the table, the region ends there
    for (size_t i = 0; i < imageState.amd.volumeRanges.size() && !probe; i++) {
        const UINT32 volumeStart = imageState.amd.volumeRanges[i].first;
        if (volumeStart > offset && volumeStart - offset >= tableSize && volumeStart - offset < regionSize) {
            msgError(PspMessages::RegionOverlapsVolume,
                     typeName
                         + usprintf(" directory region at offset %Xh "
                                    "overlaps the volume at offset %Xh, truncated",
                                    offset, volumeStart),
                     parent);
            regionSize = volumeStart - offset;
        }
    }

    UModelIndex tableIndex, regionIndex = parent;

    if (!probe) {
        // Add directory region if exists
        bool regionAdded = false;
        if (regionSize > tableSize) {
            const UString dirName = typeName + UString(" directory region");
            result = insertByRange(offset, Types::DirectoryRegion, subtype, dirName, UString(), UString(), 0,
                                   regionSize, 0, parent, index);
            // The region of a directory can overlap another one, the table is added without it then
            regionAdded = result == U_SUCCESS || result == U_DIR_ALREADY_EXIST;
            if (regionAdded)
                regionIndex = index;
        }

        // Add directory table
        const UString dirName = typeName + UString(" directory table");
        if (model->type(parent) == Types::DirectoryTableEntry)
            model->setName(parent, model->name(parent) + dirName);
        UString details = usprintf("Entry count: %u\nChecksum: %08Xh, ", numEntries, (UINT32)crc)
            + ((UINT32)crc == (crc >> 32) ? "valid\n"
                                          : usprintf("invalid, should be %08Xh\n", (UINT32)(crc >> 32)));
        switch (type) {
            case Subtypes::PSPDirectory:
            case Subtypes::BIOSDirectory: {
                AMD_PSPBIOS_COMMON_HEADER hdr;
                (void)reader.read(offset, hdr);
                details += usprintf("Additional info: %08Xh", hdr.AdditionalInfo.raw)
                    + (!additionalInfoKnown ? UString(", of unknown meaning\n")
                           : !additionalInfoValid
                           ? UString(", invalid or not present\n")
                           : usprintf(
                                 "\n  Info version: %01u\n  SPI erase block size: %Xh (%u)\n  Address mode: %01Xh\n",
                                 hdr.Version, spiEraseBlockSize, spiEraseBlockSize,
                                 hdr.Version ? hdr.v1.AddrMode : hdr.AddrMode));
                break;
            }
            default: break;
        }
        result = insertByRange(offset, Types::DirectoryTable, type, dirName, UString(), details, headerSize,
                               tableSize - headerSize, 0, regionIndex, tableIndex);
        if (result != U_SUCCESS && result != U_DIR_ALREADY_EXIST)
            return result;
        if (result == U_DIR_ALREADY_EXIST)
            return U_SUCCESS;
        if (!regionAdded)
            index = tableIndex;
    }

    // A parse stops at a table already in the tree, a probe adds nothing to it and parses each table once
    if (probe && !imageState.amd.probedDirectories.insert(offset).second)
        return U_SUCCESS;

    imageState.amd.directoryDepth++;
    switch (type) {
        case Subtypes::PSPDirectory:
            result = pspParsePSPEntries(amdImage, offset, headerSize, numEntries, tableIndex, probe);
            break;
        case Subtypes::BIOSDirectory:
            result = pspParseBIOSEntries(amdImage, offset, headerSize, numEntries, tableIndex, probe);
            break;
        case Subtypes::ComboDirectory:
            result = pspParseComboEntries(amdImage, offset, headerSize, numEntries, tableIndex, probe);
            break;
        default:
            if (!probe)
                msgWarning(PspMessages::DirectoryUnknown, UString("Unknown directory table"), parent);
            result = U_UNKNOWN_ITEM_TYPE;
            break;
    }
    imageState.amd.directoryDepth--;

    return result;
}

// A directory table at offset with a known cookie and a valid checksum, which proves one no pointer names
static bool pspDirectoryChecksumValid(const UByteArray & amdImage, const UINT32 offset)
{
    const ByteReader reader(amdImage);
    AMD_COMMON_HEADER header;
    if (!reader.read(offset, header))
        return false;
    UINT32 headerSize = sizeof(AMD_PSPBIOS_COMMON_HEADER);
    UINT32 entrySize;
    switch (header.Cookie) {
        case AMD_PSP_DIRECTORY_HEADER_SIGNATURE:
        case AMD_PSPL2_DIRECTORY_HEADER_SIGNATURE:     entrySize = sizeof(AMD_PSP_DIRECTORY_ENTRY); break;
        case AMD_BIOS_HEADER_SIGNATURE:
        case AMD_BHDL2_HEADER_SIGNATURE:               entrySize = sizeof(AMD_BIOS_DIRECTORY_ENTRY); break;
        case AMD_PSP_COMBO_DIRECTORY_HEADER_SIGNATURE:
        case AMD_PSP_BHD2_DIRECTORY_HEADER_SIGNATURE:
            headerSize = sizeof(AMD_PSP_COMBO_DIRECTORY_HEADER);
            entrySize = sizeof(AMD_PSP_COMBO_ENTRY);
            break;
        default: return false;
    }
    const UINT32 checksumOffset = offsetof(AMD_COMMON_HEADER, Checksum) + sizeof(AMD_COMMON_HEADER::Checksum);
    const UINT64 tableSize = headerSize + (UINT64)header.NumEntries * entrySize;
    return reader.fits(offset, tableSize)
        && fletcher32(amdImage.mid(offset + checksumOffset, (int)(tableSize - checksumOffset))) == header.Checksum;
}

// The probe of an embedded firmware structure at efsOffset of a ROM of span bytes at start succeeds only when one
// of its PSP directory pointers leads to a directory header, which this checks in place. Copying the ROM to probe
// each structure made data that repeats the structure's signature take time growing with the square of its size.
// With validChecksum, the directory's checksum must be valid too
bool FfsParser::amdEfsMayPointToDirectory(const UByteArray & image, const UINT32 start, const UINT32 span,
                                          const UINT32 efsOffset, const bool validChecksum)
{
    if (efsOffset >= span || (UINT64)start + span > (UINT64)image.size())
        return false;
    const ByteReader reader(image);
    const UINT32 romSize = amdRomSize(span);
    const UINT64 fetEnd = efsOffset
        + (std::min((UINT64)sizeof(AMD_EMBEDDED_FIRMWARE), (UINT64)span - efsOffset)
           & ~(UINT64)(sizeof(UINT32) - 1));
    const UINT32 pointers[] = { offsetof(AMD_EMBEDDED_FIRMWARE, PSP_Directory),
                                offsetof(AMD_EMBEDDED_FIRMWARE, NewPSP_Directory),
                                offsetof(AMD_EMBEDDED_FIRMWARE, BackupPSP_Directory) };
    for (size_t i = 0; i < sizeof(pointers) / sizeof(pointers[0]); i++) {
        const UINT64 field = (UINT64)efsOffset + pointers[i];
        UINT32 pointer = 0;
        if (field >= fetEnd || !reader.read((UINT64)start + field, pointer))
            continue;
        const UINT64 directory = amdPhysicalOffset(pointer, romSize);
        UINT32 cookie = 0;
        if (directory % 16 || directory + sizeof(UINT32) > span || !reader.read((UINT64)start + directory, cookie))
            continue;
        if (validChecksum ? pspDirectoryChecksumValid(image, (UINT32)(start + directory))
                          : isAmdDirectoryCookie(cookie))
            return true;
    }
    return false;
}

// The regions the HP ROM layout tables in an AMD image name, as offsets and sizes in it: the addresses are those
// the flash is read at. The table's signature is also text in code, so only a table at the start of a raw file
// of its GUID counts
static void hpRomLayoutRegions(const UByteArray & amdImage, std::vector<std::pair<UINT32, UINT32>> & regions)
{
    regions.clear();
    const UByteArray signature(HP_ROM_LAYOUT_SIGNATURE, HP_ROM_LAYOUT_SIGNATURE_SIZE);
    const ByteReader reader(amdImage);
    for (int found = amdImage.indexOf(signature, sizeof(EFI_FFS_FILE_HEADER)); found >= 0;
         found = amdImage.indexOf(signature, found + 1)) {
        EFI_FFS_FILE_HEADER header;
        if (!reader.read((UINT32)found - sizeof(EFI_FFS_FILE_HEADER), header)
            || UByteArray(reinterpret_cast<const char*>(&header.Name), sizeof(EFI_GUID)) != HP_ROM_LAYOUT_FILE_GUID
            || header.Type != EFI_FV_FILETYPE_RAW
            || (header.Attributes & FFS_ATTRIB_LARGE_FILE))
            continue;
        const UINT32 fileSize = uint24ToUint32(header.Size);
        std::vector<HP_ROM_LAYOUT_ENTRY> entries;
        bool terminated = false;
        if (fileSize < sizeof(EFI_FFS_FILE_HEADER)
            || !hpRomLayoutEntries(amdImage, (UINT32)found, fileSize - sizeof(EFI_FFS_FILE_HEADER), entries,
                                   terminated))
            continue;
        for (size_t i = 0; i < entries.size(); i++) {
            const UINT64 offset = amdPhysicalOffset(entries[i].Address, amdRomSize((UINT32)amdImage.size()));
            if (offset < (UINT64)amdImage.size() && entries[i].Size > 0)
                regions.push_back(std::make_pair((UINT32)offset, entries[i].Size));
        }
    }
}

// HP keeps a copy of the region holding the directories of the structure, which no pointer of the structure
// names, and its ROM layout table names both regions with the same size. A directory of the structure is looked
// for at the same place in the other region, and parsed when it is there with its cookie and a valid checksum
void FfsParser::pspParseHpCopies(const UByteArray & amdImage,
                                 const std::vector<std::pair<UINT32, UINT32>> & regions,
                                 const std::vector<std::pair<UINT32, UString>> & fetDirectories,
                                 const UModelIndex & index)
{
    const ByteReader reader(amdImage);
    for (size_t a = 0; a < regions.size(); a++) {
        for (size_t b = 0; b < regions.size(); b++) {
            if (regions[b].second != regions[a].second || regions[b].first == regions[a].first)
                continue;
            for (size_t d = 0; d < fetDirectories.size(); d++) {
                const UINT32 directory = fetDirectories[d].first;
                if (directory < regions[a].first || directory - regions[a].first >= regions[a].second)
                    continue;
                const UINT64 copy = (UINT64)regions[b].first + (directory - regions[a].first);
                UINT32 cookie = 0, copyCookie = 0;
                if (!reader.read(directory, cookie)
                    || !reader.read(copy, copyCookie)
                    || copyCookie != cookie
                    || !pspDirectoryChecksumValid(amdImage, (UINT32)copy))
                    continue;
                // Both regions can hold copies of each other, the one parsed already stays
                const UModelIndex found = model->findByBase(model->base(index) + (UINT32)copy, index);
                if (found.isValid()
                    && model->base(found) == model->base(index) + (UINT32)copy
                    && (model->type(found) == Types::DirectoryTable
                        || model->type(found) == Types::DirectoryRegion))
                    continue;
                UModelIndex copyIndex;
                if (pspParseDirectory(amdImage, (UINT32)copy, Subtypes::AnyDirectory, index, copyIndex)
                    != U_SUCCESS)
                    continue;
                msgWarning(
                    PspMessages::HpDirectoryCopy,
                    UString("Copy of the ")
                        + fetDirectories[d].second
                        + usprintf(" directory table at offset %Xh at offset %Xh, in a region HP's ROM layout "
                                   "names as large as the one at %Xh",
                                   directory, (UINT32)copy, regions[a].first),
                    copyIndex);
                model->setText(copyIndex, UString("Copy of FET ") + fetDirectories[d].second);
            }
        }
    }
}

// The size of a PSP file. The entry size can be the size of a slot, while a header states the size of the file.
// Some signed files leave the signature out of that size, it then follows right behind the signed data
static UINT32 pspFileSize(const AMD_PSP_FILE_HEADER & header, const UINT32 entrySize)
{
    if (header.Signature != AMD_PSP_FILE_HEADER_SIGNATURE
        || header.SizeInFlash < AMD_PSP_FILE_HEADER_SIZE
        || header.SizeInFlash >= entrySize) {
        return entrySize;
    }
    UINT32 signatureSize = 0;
    if (header.Signed == 1
        && header.Compressed == 0
        && header.SizeInFlash == (UINT64)AMD_PSP_FILE_HEADER_SIZE + header.SignedSize) {
        if (header.SignatureType == AMD_PSP_SIGNATURE_TYPE_RSA2048)
            signatureSize = AMD_PSP_SIGNATURE_SIZE_RSA2048;
        else if (header.SignatureType == AMD_PSP_SIGNATURE_TYPE_RSA4096)
            signatureSize = AMD_PSP_SIGNATURE_SIZE_RSA4096;
    }
    return entrySize - header.SizeInFlash >= signatureSize ? header.SizeInFlash + signatureSize
                                                           : header.SizeInFlash;
}

// The size of a signed file that is a part of a PSP file, or of the first file in front of the parts
static UINT64 pspPartSize(const AMD_PSP_FILE_HEADER & header)
{
    if (header.SizeInFlash != 0)
        return header.SizeInFlash;
    return (UINT64)AMD_PSP_FILE_HEADER_SIZE
        + header.SignedSize
        + (header.SignatureType == AMD_PSP_SIGNATURE_TYPE_RSA4096 ? AMD_PSP_SIGNATURE_SIZE_RSA4096
                                                                  : AMD_PSP_SIGNATURE_SIZE_RSA2048);
}

static UString pspFileHeaderInfo(const AMD_PSP_FILE_HEADER & header)
{
    UString info = usprintf("Signed size: %Xh (%u)\nCompressed: %s\n", header.SignedSize, header.SignedSize,
                            header.Compressed != 0 ? "Yes" : "No");
    if (header.Compressed != 0)
        info += usprintf("Uncompressed size: %Xh (%u)\n", header.UncompressedSize, header.UncompressedSize);
    return info;
}

// Reads the table of parts of a PSP file, the first of which follows the file with the table. Returns the end of
// the last part, or 0 when the file has no such table
static UINT32 pspFileParts(const ByteReader & reader, const UINT32 offset, const UINT32 size,
                           std::vector<AMD_PSP_FILE_PART> & parts)
{
    parts.clear();
    AMD_PSP_FILE_HEADER header;
    if (size < AMD_PSP_FILE_HEADER_SIZE || !reader.read(offset, header))
        return 0;
    UINT64 next = pspPartSize(header);
    for (UINT64 i = 0; i + sizeof(AMD_PSP_FILE_PART) <= header.SignedSize; i += sizeof(AMD_PSP_FILE_PART)) {
        AMD_PSP_FILE_PART part;
        if (!reader.read((UINT64)offset + AMD_PSP_FILE_HEADER_SIZE + i, part) || part.Offset == 0)
            break;
        if ((parts.empty() ? part.Offset != next : part.Offset < next)
            || (UINT64)part.Offset + AMD_PSP_FILE_HEADER_SIZE > size
            || parts.size() == AMD_PSP_FILE_MAX_PARTS)
            return 0;
        parts.push_back(part);
        next = (UINT64)part.Offset + AMD_PSP_FILE_HEADER_SIZE;
    }
    if (parts.empty() || !reader.read((UINT64)offset + parts.back().Offset, header))
        return 0;
    const UINT64 end = parts.back().Offset + pspPartSize(header);
    return end <= size ? (UINT32)end : 0;
}

// Erased flash or zeros where a directory should start, so there is none
static bool isBlankCookie(const UByteArray & amdImage, const UINT32 offset)
{
    UINT32 cookie = 0;
    return ByteReader(amdImage).read(offset, cookie) && (cookie == 0 || cookie == 0xFFFFFFFF);
}

// A pointer of the embedded firmware structure as a line of its info, with the offset it leads to
static UString efsPointerInfo(const UString & name, const UINT32 pointer, const UINT32 offset, const bool found)
{
    UString info = name + usprintf(" pointer: %08Xh, ", pointer);
    if (pointer == 0 || pointer == 0xFFFFFFFF)
        info += "not provided";
    else if (offset == UINT32_MAX)
        info += "outside of the image";
    else if (!found)
        info += usprintf("no directory at offset %Xh", offset);
    else
        info += usprintf("offset %Xh", offset);
    return info + "\n";
}

// Parses the directories an embedded firmware structure points to. Their files are only listed, because files of
// one structure can cover directories of another one in the same ROM
USTATUS FfsParser::pspParseEFSDirectories(const UByteArray & amdImage, const UINT32 offset,
                                          const UModelIndex & parent, UModelIndex & index, AMD_EFS_ITEM & efs,
                                          const bool probe)
{
    if ((UINT64)offset + offsetof(AMD_EMBEDDED_FIRMWARE, PSP_Directory) > (UINT64)amdImage.size())
        return U_INVALID_FLASH_DESCRIPTOR;

    const ByteReader reader(amdImage);
    UINT32 fetSignature = 0;
    if (!reader.read(offset, fetSignature) || fetSignature != AMD_EMBEDDED_FIRMWARE_SIGNATURE)
        return U_INVALID_FLASH_DESCRIPTOR;

    // The structure has directory and firmware pointers up to 40h and SPI settings after them. It is cut short
    // by the end of the image, or by a directory table it points to that starts inside it.
    const UINT32 fetFullSize = sizeof(AMD_EMBEDDED_FIRMWARE);
    UINT32 fetSize = (UINT32)std::min((UINT64)fetFullSize, (UINT64)amdImage.size() - offset);
    fetSize &= ~(UINT32)(sizeof(UINT32) - 1);
    if (fetSize <= offsetof(AMD_EMBEDDED_FIRMWARE, PSP_Directory)) {
        if (!probe)
            msgError(AmdImageMessages::EmbeddedFirmwareTooSmall,
                     usprintf("FET candidate found at offset %Xh, too small to contain at least one directory "
                              "table pointer",
                              offset),
                     parent);
        return U_INVALID_FLASH_DESCRIPTOR;
    }
    UINT32 endOffset = offset + fetSize;

    // Get some info about root firmwares
    USTATUS result;
    struct ptrList {
        const char* name;
        const UINT32 ptrOffs;
    };
    if (!probe) {
        // Its tables and files go right into the AMD image or bank, a copy in an EFS backup file gets its own item
        if (model->type(parent) == Types::Image) {
            index = parent;
        }
        else {
            UModelIndex containerIndex = imageIndex(parent);
            result = insertByRange(model->base(parent) - model->base(containerIndex), Types::Image,
                                   Subtypes::AmdImage, UString("Embedded firmware structure"), UString(),
                                   UString(), 0, (UINT32)amdImage.size(), 0, parent, index);
            if (result == U_DIR_ALREADY_EXIST) {
                const UINT32 efsOffset = model->base(parent) - model->base(containerIndex);
                msgInfo(AmdImageMessages::EmbeddedFirmwareAlreadyParsed,
                        model->name(index) + usprintf(" at offset %Xh was already parsed", efsOffset), index);
                return U_SUCCESS;
            }
            if (result != U_SUCCESS)
                return result;
        }

        const struct ptrList firmwares[] = { { "IMC", offsetof(AMD_EMBEDDED_FIRMWARE, IMC_Firmware) },
                                             { "GEC", offsetof(AMD_EMBEDDED_FIRMWARE, GEC_Firmware) },
                                             { "xHCI", offsetof(AMD_EMBEDDED_FIRMWARE, xHCI_Firmware) } };
        for (const auto & fw : firmwares) {
            const UINT32 fwPtrOffs = fw.ptrOffs + offset;
            UINT32 fwPtr = 0;
            (void)reader.read(fwPtrOffs, fwPtr);
            const UINT32 fwOffs = pspDirectoryOffset(amdImage, fwPtr);
            efs.pointers += efsPointerInfo(UString(fw.name) + UString(" firmware"), fwPtr, fwOffs, true);
        }
    }

    // The specification between SoCs changed a lot, and at this point the
    // SoC/PSP ID isn't known. Attempt to decode all tables without assuming
    // to find a specific type
    UString fetStrippedBy;
    int foundDirs = 0;
    USTATUS overall = U_INVALID_STORE;
    UModelIndex childIndex;
    std::vector<std::pair<UINT32, UString>> fetDirectories;

    // At least, one PSP directory is mandatory (but on very ancient platforms
    // FET can be without any PSP or BIOS dirs, only firmwares)
    const struct ptrList pspDirs[] = { { "PSP", offsetof(AMD_EMBEDDED_FIRMWARE, PSP_Directory) },
                                       { "NewPSP", offsetof(AMD_EMBEDDED_FIRMWARE, NewPSP_Directory) },
                                       { "BackupPSP", offsetof(AMD_EMBEDDED_FIRMWARE, BackupPSP_Directory) } };
    for (const auto & dir : pspDirs) {
        const UINT32 dirPtrOffs = dir.ptrOffs + offset;
        if (dirPtrOffs < endOffset) {
            result = U_INVALID_PARAMETER;
            UINT32 dirPtr = 0;
            (void)reader.read(dirPtrOffs, dirPtr);
            // A pointer of 0 or FFFFFFFFh is unused
            if (dirPtr == 0 || dirPtr == 0xFFFFFFFF) {
                efs.pointers += efsPointerInfo(UString(dir.name) + UString(" directory"), dirPtr, 0, false);
                continue;
            }
            const UINT32 dirOffs = pspDirectoryOffset(amdImage, dirPtr);
            // The backup pointer of an A/B recovery layout leads to the ISH table of a slot, which has no cookie
            UINT32 cookie = 0;
            const bool slotHeader = dir.ptrOffs == offsetof(AMD_EMBEDDED_FIRMWARE, BackupPSP_Directory)
                && dirOffs < UINT32_MAX
                && !(reader.read(dirOffs, cookie) && isAmdDirectoryCookie(cookie))
                && isAmdSlotHeader(amdImage, dirOffs);
            if (slotHeader)
                result = pspParseISHDirectory(amdImage, dirOffs, index, childIndex, probe);
            else if (dirOffs < UINT32_MAX)
                result = pspParseDirectory(amdImage, dirOffs, Subtypes::AnyDirectory, index, childIndex, probe);
            efs.pointers +=
                efsPointerInfo(UString(dir.name) + UString(" directory"), dirPtr, dirOffs, result == U_SUCCESS);
            if (result == U_SUCCESS) {
                if (dirOffs > offset && dirOffs < endOffset) {
                    fetStrippedBy = usprintf("%s directory table at offset %Xh", dir.name, dirOffs);
                    endOffset = dirOffs;
                }
                if (!probe) {
                    model->setText(childIndex, usprintf("FET %s", dir.name));
                    model->addInfoLine(childIndex, usprintf("FET pointer: %s", dir.name));
                    if (!slotHeader)
                        fetDirectories.push_back(std::make_pair(dirOffs, UString(dir.name)));
                }
                foundDirs++;
            }
            else {
                if (!probe && !isBlankCookie(amdImage, dirOffs))
                    msgError(AmdImageMessages::PspDirectoryInvalid,
                             usprintf("%s directory table is invalid (%08Xh)", dir.name, dirPtr), index);
                overall = result;
            }
        }
    }
    if (foundDirs == 0)
        return overall;

    // BIOS directories is not mandatory for some ancient platforms, only count found dirs for now
    foundDirs = 0;
    const struct ptrList biosDirs[] = { { "BIOS0", offsetof(AMD_EMBEDDED_FIRMWARE, BIOS0_Entry) },
                                        { "BIOS1", offsetof(AMD_EMBEDDED_FIRMWARE, BIOS1_Entry) },
                                        { "BIOS2", offsetof(AMD_EMBEDDED_FIRMWARE, BIOS2_Entry) },
                                        { "BIOS3", offsetof(AMD_EMBEDDED_FIRMWARE, BIOS3_Entry) } };
    for (const auto & dir : biosDirs) {
        const UINT32 dirPtrOffs = dir.ptrOffs + offset;
        if (dirPtrOffs < endOffset) {
            result = U_INVALID_PARAMETER;
            UINT32 dirPtr = 0;
            (void)reader.read(dirPtrOffs, dirPtr);
            if (dirPtr == 0 || dirPtr == 0xFFFFFFFF) {
                efs.pointers += efsPointerInfo(UString(dir.name) + UString(" directory"), dirPtr, 0, false);
                continue;
            }
            const UINT32 dirOffs = pspDirectoryOffset(amdImage, dirPtr);
            if (dirOffs < UINT32_MAX)
                result = pspParseDirectory(amdImage, dirOffs, Subtypes::AnyDirectory, index, childIndex, probe);
            efs.pointers +=
                efsPointerInfo(UString(dir.name) + UString(" directory"), dirPtr, dirOffs, result == U_SUCCESS);
            if (result == U_SUCCESS) {
                if (dirOffs > offset && dirOffs < endOffset) {
                    fetStrippedBy = usprintf("%s directory table at offset %Xh", dir.name, dirOffs);
                    endOffset = dirOffs;
                }
                if (!probe) {
                    model->setText(childIndex, usprintf("FET %s", dir.name));
                    model->addInfoLine(childIndex, usprintf("FET pointer: %s", dir.name));
                    fetDirectories.push_back(std::make_pair(dirOffs, UString(dir.name)));
                }
                foundDirs++;
            }
            else {
                if (!probe && !isBlankCookie(amdImage, dirOffs))
                    msgError(AmdImageMessages::BiosDirectoryInvalid,
                             usprintf("%s directory table is invalid (%08Xh)", dir.name, dirPtr), index);
            }
        }
    }

    // Only a structure of the ROM itself, a copy in an EFS backup file has offsets of its own
    if (!probe && model->type(parent) == Types::Image)
        pspParseHpCopies(amdImage, imageState.amd.hpRegions, fetDirectories, index);

    if (!probe) {
        efs.offset = offset;
        efs.endOffset = endOffset;
        efs.maxPspOffset = imageState.amd.maxOffset;
        efs.strippedBy = fetStrippedBy;
    }
    return U_SUCCESS;
}

// Adds the files the directories parsed so far list
void FfsParser::pspAddListedFiles(const UByteArray & amdImage, const UModelIndex & index)
{
    const ByteReader reader(amdImage);
    USTATUS result;
    // Sort files by offset, then larger size, BIOS before PSP directory, parent's base and flags. The specs
    // hold strings, so they are sorted as objects, and equal ones keep the order of their directories.
    std::stable_sort(imageState.amd.files.begin(), imageState.amd.files.end(),
                     [](const PSP_FILE_SPEC & a, const PSP_FILE_SPEC & b) {
                         if (a.offset != b.offset)
                             return a.offset < b.offset;
                         if (a.size != b.size)
                             return a.size > b.size;
                         if (a.dir != b.dir)
                             return a.dir > b.dir;
                         if (a.parent != b.parent)
                             return a.parent < b.parent;
                         return a.flags < b.flags;
                     });
    // Group identical binaries with same offset and size, drop with same parents
    UINT32 prevParentBase, prevOffset, prevSize;
    prevParentBase = prevOffset = prevSize = UINT32_MAX;
    std::vector<std::vector<PSP_FILE_SPEC*>> quantiList;
    for (auto & f : imageState.amd.files) {
        if (prevParentBase == f.parent)
            continue;
        prevParentBase = f.parent;
        if (prevOffset != f.offset || prevSize != f.size)
            quantiList.push_back(std::vector<PSP_FILE_SPEC*>());
        prevOffset = f.offset;
        prevSize = f.size;
        quantiList.back().push_back(&f);
    }
    // This complicated logic is only to get informed
    // about duplicated binaries properties are identical or not
    for (const auto & qf : quantiList) {
        int nameDiff, typeDiff, subDiff, instDiff, romDiff, dirDiff, wrDiff, flagsDiff, rstDiff, cpyDiff, roDiff,
            compDiff, regDiff, destDiff;
        bool first = true;
        PSP_FILE_SPEC ref;
        for (const auto* f : qf) {
            if (first) {
                ref = *f;
                nameDiff = typeDiff = subDiff = instDiff = romDiff = dirDiff = wrDiff = flagsDiff = rstDiff =
                    cpyDiff = roDiff = compDiff = regDiff = destDiff = 0;
                first = false;
            }
            else {
                nameDiff += ref.name == f->name ? 0 : 1;
                typeDiff += ref.type == f->type ? 0 : 1;
                subDiff += ref.sub == f->sub ? 0 : 1;
                instDiff += ref.inst == f->inst ? 0 : 1;
                romDiff += ref.rom == f->rom ? 0 : 1;
                dirDiff += ref.dir == f->dir ? 0 : 1;
                wrDiff += ref.wr == f->wr ? 0 : 1;
                flagsDiff += ref.flags == f->flags ? 0 : 1;
                if (f->dir) {
                    rstDiff += ref.rst == f->rst ? 0 : 1;
                    cpyDiff += ref.cpy == f->cpy ? 0 : 1;
                    roDiff += ref.ro == f->ro ? 0 : 1;
                    compDiff += ref.comp == f->comp ? 0 : 1;
                    regDiff += ref.reg == f->reg ? 0 : 1;
                    destDiff += ref.dest == f->dest ? 0 : 1;
                }
            }
        }
        UString nameStr = nameDiff ? "Different types from multiple parents" : ref.name;
        if ((subDiff || ref.sub || instDiff || ref.inst) && !(subDiff && instDiff)) {
            nameStr += " ("
                + UString(subDiff ? "*" : usprintf("%X", ref.sub))
                + ":"
                + UString(instDiff ? "*" : usprintf("%01X", ref.inst))
                + ")";
        }
        if (ref.size == 0 || ref.size == UINT32_MAX) {
            msgInfo(PspMessages::FileWithoutSize,
                    usprintf("Skipping %s directory regular file with no size: ",
                             dirDiff ? "PSP/BIOS" : (ref.dir ? "BIOS" : "PSP"))
                        + nameStr,
                    model->findByBase(ref.parent, index));
            continue;
        }
        UString typeStr = "Type: " + UString(typeDiff ? "*" : usprintf("%02Xh", ref.type));
        typeStr += dirDiff ? " (different directories types)"
                           : usprintf(" (%s directory file)", ref.dir ? "BIOS" : "PSP");
        const UString subStr = "Subprogram: " + UString(subDiff ? "*" : usprintf("%02Xh", ref.sub));
        const UString instStr = "Instance: " + UString(instDiff ? "*" : usprintf("%01Xh", ref.inst));
        const UString romStr = "ROM ID: " + UString(romDiff ? "*" : usprintf("%01Xh", ref.rom));
        const UString wrStr = "Writable: " + UString(wrDiff ? "*" : ref.wr ? "Yes" : "No");
        const UString flagsStr = "Flags: " + UString(flagsDiff ? "*" : usprintf("%04Xh", ref.flags));
        UString infoStr = typeStr + "\n" + subStr + "\n" + instStr + "\n" + romStr + "\n" + wrStr + "\n";
        if (!dirDiff && ref.dir) {
            const UString rstStr = "Reset image: " + UString(rstDiff ? "*" : ref.rst ? "Yes" : "No");
            const UString cpyStr = "Copy image: " + UString(cpyDiff ? "*" : ref.cpy ? "Yes" : "No");
            const UString roStr = "Read only: " + UString(roDiff ? "*" : ref.ro ? "Yes" : "No");
            const UString compStr = "Compressed: " + UString(compDiff ? "*" : ref.comp ? "Yes" : "No");
            const UString regStr = "Region type: " + UString(regDiff ? "*" : usprintf("%02Xh", ref.reg));
            const UString destStr = "Destination: " + UString(destDiff ? "*" : usprintf("%" PRIX64 "h", ref.dest));
            infoStr += rstStr
                + "\n"
                + cpyStr
                + "\n"
                + roStr
                + "\n"
                + compStr
                + "\n"
                + flagsStr
                + "\n"
                + regStr
                + "\n"
                + destStr
                + "\n";
        }
        else
            infoStr += flagsStr + "\n";
        UString textStr = "Type " + UString(typeDiff ? "*" : usprintf("%02Xh", ref.type));
        if (subDiff || ref.sub)
            textStr += ", Subprogram " + UString(subDiff ? "*" : usprintf("%Xh", ref.sub));
        if (instDiff || ref.inst)
            textStr += ", Instance " + UString(instDiff ? "*" : usprintf("%01Xh", ref.inst));
        first = true;
        const UINT8 subtype =
            dirDiff ? Subtypes::AnyDirectory : (ref.dir ? Subtypes::BIOSDirectory : Subtypes::PSPDirectory);
        for (const auto* f : qf) {
            UINT32 fileSize = f->size;
            UString entrySizeInfo;
            const bool hasHeader =
                f->size >= AMD_PSP_FILE_HEADER_SIZE && reader.fits(f->offset, AMD_PSP_FILE_HEADER_SIZE);
            if (f->type == AMD_BIOS_BIN && f->comp) {
                // A compressed BIOS binary has a header with the size of the data after it,
                // its entry states the uncompressed size
                UINT32 dataSize = 0;
                if (hasHeader)
                    (void)reader.read((UINT64)f->offset + 0x14, dataSize);
                if (dataSize > 0 && dataSize <= f->size - AMD_PSP_FILE_HEADER_SIZE)
                    fileSize = AMD_PSP_FILE_HEADER_SIZE + dataSize;
            }
            else if (hasHeader) {
                AMD_PSP_FILE_HEADER header;
                std::vector<AMD_PSP_FILE_PART> parts;
                const UINT32 partsEnd = pspFileParts(reader, f->offset, f->size, parts);
                if (partsEnd != 0)
                    fileSize = partsEnd;
                else if (reader.read(f->offset, header))
                    fileSize = pspFileSize(header, f->size);
            }
            if (fileSize != f->size)
                entrySizeInfo = usprintf("Entry size: %Xh (%u)\n", f->size, f->size);

            // Preprocess special file types
            UByteArray uncompressed;
            bool compressed = false;
            if (first) {
                first = false;
                if (f->type == AMD_BIOS_BIN && f->comp) {
                    // Entries naming one destination are a fact: the data's items keep their addresses
                    if (f->dir && !dirDiff && !destDiff)
                        imageState.amd.biosImages.push_back(
                            std::make_pair(offsetToBase(index, f->offset), f->dest));
                    result = decompressBios(amdImage.mid(f->offset, fileSize), uncompressed);
                    if (result == U_SUCCESS) {
                        compressed = true;
                        infoStr += usprintf("Compression algorithm: Zlib\nDecompressed size: %Xh (%u)\n",
                                            (UINT32)uncompressed.size(), (UINT32)uncompressed.size());
                    }
                    else {
                        infoStr += "Compression algorithm: unknown\n";
                        msgError(PspMessages::FileUnpackFailed,
                                 UString("Decompression failed with error: ") + errorCodeToUString(result),
                                 model->findByBase(f->parent, index));
                    }
                }
            }
            const PSP_FILE_ITEM file = { f->offset,  fileSize,     f->parent, f->type, f->dir != 0,
                                         compressed, uncompressed, nameStr,   textStr, infoStr + entrySizeInfo,
                                         subtype };

            // A file in a volume is added once the volume is parsed, into the item that holds it
            if (inAmdVolume(file.offset, file.size)) {
                imageState.amd.deferredFiles.push_back(file);
                continue;
            }
            UModelIndex fileIndex;
            pspAddFile(amdImage, file, index, fileIndex);
        }
    }
}

// Adds the item of an embedded firmware structure whose directories are parsed
void FfsParser::pspAddEFSTable(const UByteArray & amdImage, const AMD_EFS_ITEM & efs, const UModelIndex & index)
{
    const UINT32 fetHdrSize = sizeof(AMD_EMBEDDED_FIRMWARE::Signature);
    const UINT32 fetFullSize = sizeof(AMD_EMBEDDED_FIRMWARE);
    const UINT32 fetSpiSettingsOffset = 0x40;
    const UINT32 offset = efs.offset;
    const UINT32 fetSize = efs.endOffset - offset;
    UString fetInfo;
    UINT32 efsGeneration = 0;
    if (fetSize >= offsetof(AMD_EMBEDDED_FIRMWARE, BIOS3_Entry)
        && ByteReader(amdImage).read(offset + offsetof(AMD_EMBEDDED_FIRMWARE, EFS_Generation), efsGeneration))
        fetInfo += usprintf("EFS generation: %Xh\n", efsGeneration);
    else
        fetInfo += "EFS generation: not present\n";
    fetInfo += efs.pointers;
    fetInfo += usprintf("Maximum PSP offset: %" PRIX64 "h\n", efs.maxPspOffset - 1);
    if (fetSize < fetFullSize && !efs.strippedBy.isEmpty())
        fetInfo += "Stripped by " + efs.strippedBy + "\n";
    if (fetSize > fetSpiSettingsOffset) {
        fetInfo += "SPI settings:";
        for (UINT32 i = fetSpiSettingsOffset; i < fetSize; i++)
            fetInfo += usprintf(" %02X", (UINT8)amdImage.at(offset + i));
        fetInfo += "\n";
    }
    UModelIndex childIndex;
    insertByRange(offset, Types::DirectoryTable, Subtypes::FirmwareEntryTable, "Firmware entry table", UString(),
                  fetInfo, fetHdrSize, fetSize - fetHdrSize, 0, index, childIndex);
}

// Parses an embedded firmware structure with its directories and their files
USTATUS FfsParser::pspParseEFStructure(const UByteArray & amdImage, const UINT32 offset,
                                       const UModelIndex & parent, UModelIndex & index)
{
    AMD_EFS_ITEM efs = AMD_EFS_ITEM();
    imageState.amd.files.clear();
    const USTATUS result = pspParseEFSDirectories(amdImage, offset, parent, index, efs);
    if (result != U_SUCCESS)
        return result;
    pspAddListedFiles(amdImage, index);
    pspAddEFSTable(amdImage, efs, index);
    return U_SUCCESS;
}

// Parses the directories no other table of a ROM names, such as backup copies only the BIOS knows. They start at
// multiples of 4 KB, and their checksum has to be valid. What looks like one in a volume is data of a file
void FfsParser::pspParseUnnamedDirectories(const UByteArray & amdImage, const UModelIndex & index)
{
    const ByteReader reader(amdImage);
    UINT32 cookie = 0;
    for (UINT64 offset = 0; reader.read(offset, cookie); offset += AMD_DIRECTORY_ALIGNMENT) {
        const UINT32 directory = (UINT32)offset;
        if (!isAmdDirectoryCookie(cookie)
            || inAmdVolume(directory, sizeof(AMD_PSPBIOS_COMMON_HEADER))
            || !pspDirectoryChecksumValid(amdImage, directory))
            continue;
        const UINT32 base = model->base(index) + directory;
        const UModelIndex found = model->findByBase(base, index);
        if (found.isValid()
            && model->base(found) == base
            && (model->type(found) == Types::DirectoryTable || model->type(found) == Types::DirectoryRegion))
            continue;
        UModelIndex directoryIndex;
        if (pspParseDirectory(amdImage, directory, Subtypes::AnyDirectory, index, directoryIndex) == U_SUCCESS
            && !imageState.amd.missingStart)
            msgInfo(PspMessages::DirectoryNotListed,
                    model->name(directoryIndex)
                        + usprintf(" at offset %Xh, which no other table names", directory),
                    directoryIndex);
    }
}


const UINT32 FfsParser::amdEfsOffsets[8] = { 0x20000,  0xFA0000, 0xF20000, 0xE20000,
                                             0xC20000, 0x820000, 0x120000, 0x1000 };

// Whether a ROM starts at the first byte of an image of at most 32 MB, with an embedded firmware structure at
// efsOffset that points to a directory, as parseAMDImage probes each structure it finds
bool FfsParser::amdRomAt(const UByteArray & image, const UINT32 efsOffset)
{
    imageState.amd.romSize = amdRomSize((UINT32)image.size());
    imageState.amd.slotBase = 0;
    imageState.amd.maxOffset = 0;
    imageState.amd.outOfRange = 0;
    imageState.amd.probedDirectories.clear();
    imageState.amd.files.clear();
    UModelIndex efsIndex;
    AMD_EFS_ITEM efs = AMD_EFS_ITEM();
    return pspParseEFSDirectories(image, efsOffset, UModelIndex(), efsIndex, efs, true) == U_SUCCESS;
}

// A whole body, a raw file or section that brute-force mode tries as an image, starts where its ROM does, so an
// embedded firmware structure is also taken at each offset from its start, whatever the bytes before it are, and
// the volume around such a body is not reason to give up on the ROM
USTATUS FfsParser::parseAMDImage(const UByteArray & amdImage, const UINT32 localOffset, const UModelIndex & parent,
                                 UModelIndex & index, const bool wholeBody)
{
    // An embedded firmware structure is at one of the offsets the PSP looks for it at from the start of its ROM.
    // It follows four empty bytes, or has a directory with a valid checksum when other data ends right before it.
    // A ROM is at most 32 MB, or 64 MB when its directories name flash offsets past 32 MB, and one starting at a
    // 16 MB page of another is another bank. Of the offsets a structure can be at, the one its directories
    // resolve inside the ROM with is taken. All structures of a ROM are parsed, the early one at 1000h of an AM5
    // ROM after the main one.
    static const UINT32 earlyEfsOffset = 0x1000;
    static const UINT32 pageSize = 0x1000000;
    const UINT32 romSizeMax = 2 * pageSize;
    const UINT32 largeRomSizeMax = 4 * pageSize;
    const UINT32 imageSize = (UINT32)amdImage.size();
    const UINT32 efsSignature = AMD_EMBEDDED_FIRMWARE_SIGNATURE;
    const UByteArray signature(reinterpret_cast<const char*>(&efsSignature), sizeof(efsSignature));
    std::vector<UINT32> structures;
    const ByteReader reader(amdImage);
    for (int found = amdImage.indexOf(signature, sizeof(UINT32)); found >= 0;
         found = amdImage.indexOf(signature, found + 1)) {
        UINT32 before = 0;
        (void)reader.read((UINT32)found - sizeof(UINT32), before);
        bool taken = before == 0 || before == 0xFFFFFFFF;
        const UINT32 pageOffset = (UINT32)found % pageSize;
        const UINT32 pageStart = (UINT32)found - pageOffset;
        if (!taken
            && std::find(std::begin(amdEfsOffsets), std::end(amdEfsOffsets), pageOffset)
                != std::end(amdEfsOffsets))
            taken = amdEfsMayPointToDirectory(amdImage, pageStart, std::min(imageSize - pageStart, romSizeMax),
                                              pageOffset, true);
        if (taken)
            structures.push_back((UINT32)found);
    }
    if (wholeBody) {
        for (size_t i = 0; i < sizeof(amdEfsOffsets) / sizeof(amdEfsOffsets[0]); i++) {
            UINT32 value = 0;
            if (reader.read(amdEfsOffsets[i], value)
                && value == efsSignature
                && std::find(structures.begin(), structures.end(), amdEfsOffsets[i]) == structures.end())
                structures.push_back(amdEfsOffsets[i]);
        }
        std::sort(structures.begin(), structures.end());
    }
    std::stable_sort(structures.begin(), structures.end(), [](UINT32 a, UINT32 b) {
        return (a % pageSize != earlyEfsOffset) && (b % pageSize == earlyEfsOffset);
    });

    struct AmdRom {
        UINT32 start;
        UINT32 end;
        std::vector<UINT32> efs;
    };
    std::vector<AmdRom> roms;
    UModelIndex efsIndex;
    // Parses the structure of a ROM of the span given without adding items, counting the entries outside of it
    auto probeRom = [&](const UINT32 start, const UINT32 span, const UINT32 efsOffset) {
        imageState.amd.romSize = amdRomSize(span);
        imageState.amd.slotBase = 0;
        imageState.amd.maxOffset = 0;
        imageState.amd.outOfRange = 0;
        imageState.amd.probedDirectories.clear();
        imageState.amd.files.clear();
        AMD_EFS_ITEM efs = AMD_EFS_ITEM();
        return U_SUCCESS
            == pspParseEFSDirectories(amdImage.mid(start, span), efsOffset, UModelIndex(), efsIndex, efs, true);
    };
    for (size_t k = 0; k < structures.size(); k++) {
        const UINT32 efs = structures[k];
        UINT32 bestStart = UINT32_MAX, bestSpan = 0, bestOutOfRange = UINT32_MAX;
        bool joined = false;
        // A structure at an offset a ROM keeps it at is tried first as that of a ROM starting with the image. A
        // 16 MB image with its structure at 820000h is one ROM, and an 8 MB one at 800000h would mask addresses
        // the PSP reads in the first half into the second
        std::vector<size_t> order;
        const size_t offsetCount = sizeof(amdEfsOffsets) / sizeof(amdEfsOffsets[0]);
        for (size_t i = 0; i < offsetCount; i++) {
            if (amdEfsOffsets[i] == efs)
                order.push_back(i);
        }
        for (size_t i = 0; i < offsetCount; i++) {
            if (amdEfsOffsets[i] != efs)
                order.push_back(i);
        }
        for (size_t o = 0; o < order.size() && !joined; o++) {
            const size_t i = order[o];
            if (efs < amdEfsOffsets[i])
                continue;
            const UINT32 start = efs - amdEfsOffsets[i];
            if (amdEfsOffsets[i] == earlyEfsOffset && start % pageSize)
                continue;
            // Inside a ROM found already, it is another structure of it or one starting another page of it
            AmdRom* holder = NULL;
            for (size_t r = 0; r < roms.size(); r++) {
                if (start >= roms[r].start && start < roms[r].end)
                    holder = &roms[r];
            }
            if (holder && start != holder->start && (start - holder->start) % pageSize)
                continue;
            UINT32 span = std::min(imageSize - start, romSizeMax);
            if (!amdEfsMayPointToDirectory(amdImage, start, span, amdEfsOffsets[i]))
                continue;
            if (!probeRom(start, span, amdEfsOffsets[i]))
                continue;
            // A larger ROM is taken only when its directories resolve more of their entries inside it
            UINT32 outOfRange = imageState.amd.outOfRange;
            if (outOfRange > 0 && imageState.amd.maxOffset > span && imageSize - start > span) {
                const UINT32 largeSpan = std::min(imageSize - start, largeRomSizeMax);
                if (probeRom(start, largeSpan, amdEfsOffsets[i]) && imageState.amd.outOfRange < outOfRange) {
                    span = largeSpan;
                    outOfRange = imageState.amd.outOfRange;
                }
            }
            if (holder && start == holder->start) {
                holder->efs.push_back(efs);
                joined = true;
            }
            else if (outOfRange < bestOutOfRange) {
                bestStart = start;
                bestSpan = span;
                bestOutOfRange = outOfRange;
                if (bestOutOfRange == 0)
                    break;
            }
        }
        if (!joined && bestStart != UINT32_MAX) {
            AmdRom rom = { bestStart, bestStart + bestSpan, std::vector<UINT32>() };
            rom.efs.push_back(efs);
            roms.push_back(rom);
        }
    }
    if (roms.empty()) {
        // This is not an error to be reported here, as this is the way to stop parsing non-AMD images
        return U_ITEM_NOT_FOUND;
    }
    std::sort(roms.begin(), roms.end(), [](const AmdRom & a, const AmdRom & b) { return a.start < b.start; });
    for (size_t i = 0; i + 1 < roms.size(); i++)
        roms[i].end = std::min(roms[i].end, roms[i + 1].start);

    // A ROM that starts inside a volume, with its structure in it too, is the contents of a file of the volume,
    // and the image is parsed as UEFI image to show the volume
    bool wrapped = false;
    if (roms.back().start > 0 && !wholeBody) {
        findAmdVolumes(amdImage, parent);
        for (size_t i = 0; i < roms.size(); i++) {
            for (size_t v = 0; v < imageState.amd.volumeRanges.size(); v++) {
                if (imageState.amd.volumeRanges[v].first < roms[i].start
                    && roms[i].efs[0] < imageState.amd.volumeRanges[v].second)
                    wrapped = true;
            }
        }
        imageState.amd.volumeRanges.clear();
    }
    if (wrapped)
        return U_ITEM_NOT_FOUND;
    const bool banks = roms.size() > 1 || roms[0].start > 0 || roms[0].end < imageSize;

    // Add AMD image tree item
    index = model->addItem(localOffset, Types::Image, Subtypes::AmdImage, "AMD image", UString(), UString(),
                           UByteArray(), amdImage, UByteArray(), Fixed, parent);
    UModelIndex amdIndex = index;
    // HP's ROM layout table can lie outside the bank whose regions it names
    std::vector<std::pair<UINT32, UINT32>> hpRegions;
    hpRomLayoutRegions(amdImage, hpRegions);

    for (size_t i = 0; i < roms.size(); i++) {
        UModelIndex bankIndex = amdIndex;
        const UByteArray bankImage = amdImage.mid(roms[i].start, roms[i].end - roms[i].start);
        if (banks) {
            bankIndex =
                model->addItem(roms[i].start, Types::Image, Subtypes::AmdImage, usprintf("Bank %u", (UINT32)i),
                               UString(), UString(), UByteArray(), bankImage, UByteArray(), Fixed, amdIndex);
        }
        imageState.amd.romSize = amdRomSize((UINT32)bankImage.size());
        imageState.amd.slotBase = 0;
        imageState.amd.hpRegions.clear();
        for (size_t r = 0; r < hpRegions.size(); r++) {
            if (hpRegions[r].first >= roms[i].start && hpRegions[r].first < roms[i].end)
                imageState.amd.hpRegions.push_back(
                    std::make_pair(hpRegions[r].first - roms[i].start, hpRegions[r].second));
        }
        findAmdVolumes(bankImage, bankIndex);
        imageState.amd.deferredFiles.clear();
        imageState.amd.files.clear();
        std::vector<AMD_EFS_ITEM> parsedStructures;
        for (size_t k = 0; k < roms[i].efs.size(); k++) {
            const UINT32 efsOffset = roms[i].efs[k] - roms[i].start;
            AMD_EFS_ITEM efs = AMD_EFS_ITEM();
            if (U_SUCCESS == pspParseEFSDirectories(bankImage, efsOffset, bankIndex, efsIndex, efs)) {
                parsedStructures.push_back(efs);
            }
            else {
                msgError(AmdImageMessages::EmbeddedFirmwareIncomplete,
                         usprintf("Embedded firmware structure at offset %Xh was not fully parsed", efsOffset)
                             + (banks ? usprintf(" (bank %u)", (UINT32)i) : UString()),
                         bankIndex);
            }
        }
        pspParseUnnamedDirectories(bankImage, bankIndex);
        pspAddListedFiles(bankImage, bankIndex);
        for (size_t k = 0; k < parsedStructures.size(); k++)
            pspAddEFSTable(bankImage, parsedStructures[k], bankIndex);

        // Volumes and everything else of the bank no PSP structure covers are found between them,
        // then the PSP files inside volumes are added
        imageState.imageBase = model->base(bankIndex);
        imageState.protectedRegionsBase = imageState.imageBase;
        parseAmdRawAreas(bankIndex);
        pspAddDeferredFiles(bankImage, bankIndex);
        imageState.amd.volumeRanges.clear();

        std::pair<UModelIndex, UINT64> p;
        p.first = bankIndex;
        // The flash of the bank ends at 4 GB
        p.second = 0x100000000ULL - model->base(p.first) - amdFlashSize(model->fullSize(p.first));
        imageState.addressDiff = p.second;
        imageState.indexesAddressDiffs.push_back(p);
    }
    // Bytes around and between banks are padding or anything else a raw area holds
    if (banks) {
        imageState.imageBase = model->base(amdIndex);
        parseAmdRawAreas(amdIndex, false);
    }

    imageState.amd.files.clear();
    imageState.amd.hpRegions.clear();

    return U_SUCCESS;
}

// Parses a copy of the end of an AMD ROM. Its directories are found by their checksums, because the embedded
// firmware structure that leads to them is in the part that isn't there
USTATUS FfsParser::parseAmdFlashEnd(const UByteArray & image, const UINT32 localOffset, const UModelIndex & parent,
                                    UModelIndex & index)
{
    const ByteReader reader(image);
    UINT32 cookie = 0;
    UINT64 directory = 0;
    while (reader.read(directory, cookie)
           && !(isAmdDirectoryCookie(cookie) && pspDirectoryChecksumValid(image, (UINT32)directory)))
        directory += AMD_DIRECTORY_ALIGNMENT;
    // The AMD image the copy is in has the size of the flash
    const UModelIndex flash = imageIndex(parent);
    if (flash.isValid() && model->subtype(flash) == Subtypes::AmdImage)
        imageState.amd.romSize = amdRomSize(amdFlashSize(model->fullSize(flash)));
    if (!reader.fits(directory, sizeof(cookie)) || (UINT64)image.size() >= imageState.amd.romSize)
        return U_ITEM_NOT_FOUND;

    imageState.amd.missingStart = imageState.amd.romSize - (UINT32)image.size();
    imageState.amd.slotBase = 0;
    index = model->addItem(localOffset, Types::Image, Subtypes::AmdImage, "AMD image", UString(),
                           usprintf("Flash offset: %Xh", imageState.amd.missingStart), UByteArray(), image,
                           UByteArray(), Fixed, parent);
    findAmdVolumes(image, index);
    imageState.amd.deferredFiles.clear();
    imageState.amd.files.clear();
    pspParseUnnamedDirectories(image, index);
    pspAddListedFiles(image, index);
    parseAmdRawAreas(index);
    pspAddDeferredFiles(image, index);
    return U_SUCCESS;
}

// An AMD image, bank, directory region or PSP file, which PSP structures are placed into by range
bool FfsParser::isAmdContainer(const UModelIndex & index) const
{
    const UINT8 type = model->type(index);
    const UINT8 subtype = model->subtype(index);
    return (type == Types::Image && subtype == Subtypes::AmdImage)
        || type == Types::DirectoryRegion
        || type == Types::PspFile;
}

// Parses the bytes of an AMD image, bank, directory region or PSP file no item covers as raw areas,
// so volumes, microcode and padding fill the gaps between PSP structures. A PSP file without children
// is parsed only if a raw area item is found in it, so firmware binaries stay single items.
USTATUS FfsParser::parseAmdRawAreas(const UModelIndex & index, const bool recursive)
{
    if (!isAmdContainer(index))
        return U_SUCCESS;
    const bool pspFile = model->type(index) == Types::PspFile;

    if (model->rowCount(index) == 0 && pspFile) {
        UINT8 itemType;
        UINT32 itemOffset, itemSize, itemAltSize;
        const UByteArray body = model->body(index);
        if (U_SUCCESS == findNextRawAreaItem(index, body, 0, itemType, itemOffset, itemSize, itemAltSize))
            return parseRawArea(index);
        return U_SUCCESS;
    }
    parseGaps(index, true, recursive);
    return U_SUCCESS;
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
                parseAmdRawAreas(children[i]);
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

// Finds the volumes of a bank before its PSP structures are added, a PSP file in one is added into it later
void FfsParser::findAmdVolumes(const UByteArray & bankImage, const UModelIndex & bankIndex)
{
    imageState.amd.volumeRanges.clear();
    // What the search reports is reported again when the bank is parsed
    const size_t messageCount = messagesVector.size();
    const UINT64 bankSize = (UINT64)bankImage.size();
    UINT8 itemType;
    UINT32 itemOffset = 0, itemSize = 0, itemAltSize = 0;
    USTATUS result = findNextRawAreaItem(bankIndex, bankImage, 0, itemType, itemOffset, itemSize, itemAltSize);
    while (result == U_SUCCESS && itemSize > 0) {
        const UINT64 itemEnd = std::min((UINT64)itemOffset + itemSize, bankSize);
        if (itemType == Types::Volume)
            imageState.amd.volumeRanges.push_back(std::make_pair(itemOffset, (UINT32)itemEnd));
        if (itemEnd >= bankSize)
            break;
        result = findNextRawAreaItem(bankIndex, bankImage, (UINT32)itemEnd, itemType, itemOffset, itemSize,
                                     itemAltSize);
    }
    messagesVector.resize(messageCount);
}

// A range inside a volume or across its boundary, but not one holding a whole volume
bool FfsParser::inAmdVolume(const UINT32 offset, const UINT32 size) const
{
    const UINT64 end = (UINT64)offset + size;
    for (size_t i = 0; i < imageState.amd.volumeRanges.size(); i++) {
        const UINT32 volumeStart = imageState.amd.volumeRanges[i].first;
        const UINT32 volumeEnd = imageState.amd.volumeRanges[i].second;
        if (offset < volumeEnd && volumeStart < end && !(offset <= volumeStart && volumeEnd <= end))
            return true;
    }
    return false;
}

// Adds a PSP or BIOS directory file into the item that holds its range, and parses what is known to be in it
USTATUS FfsParser::pspAddFile(const UByteArray & amdImage, const PSP_FILE_ITEM & file, const UModelIndex & index,
                              UModelIndex & fileIndex)
{
    const UModelIndex entryIndex = model->findByBase(file.parent, index);
    USTATUS result = insertByRange(file.offset, Types::PspFile, file.subtype, file.name, file.text, file.info, 0,
                                   file.size, 0, entryIndex, fileIndex);
    if (result != U_SUCCESS)
        return result;
    pspParseFile(amdImage, file, fileIndex);
    return U_SUCCESS;
}

// Parses what is known to be in a PSP or BIOS directory file
void FfsParser::pspParseFile(const UByteArray & amdImage, const PSP_FILE_ITEM & file,
                             const UModelIndex & fileIndex)
{
    UModelIndex dumbIndex;
    if (!file.biosDirectory && file.type == AMD_EFS_BACKUP) {
        // A copy of the structure is parsed with lists of its own, the ones of the outer structure stay
        const UINT64 maxOffset = imageState.amd.maxOffset;
        std::vector<PSP_FILE_SPEC> filesList;
        std::vector<std::pair<UINT32, UINT32>> volumeRanges;
        std::vector<PSP_FILE_ITEM> deferredFiles;
        std::vector<std::pair<UINT32, UINT64>> biosImages;
        imageState.amd.files.swap(filesList);
        imageState.amd.volumeRanges.swap(volumeRanges);
        imageState.amd.deferredFiles.swap(deferredFiles);
        imageState.amd.biosImages.swap(biosImages);
        pspParseEFStructure(amdImage.mid(file.offset, file.size), 0, fileIndex, dumbIndex);
        imageState.amd.files.swap(filesList);
        imageState.amd.volumeRanges.swap(volumeRanges);
        imageState.amd.deferredFiles.swap(deferredFiles);
        imageState.amd.biosImages.swap(biosImages);
        imageState.amd.maxOffset = maxOffset;
    }
    else if (file.biosDirectory && file.type == AMD_BIOS_BIN) {
        if (file.compressed && !file.uncompressed.isEmpty()) {
            model->setUncompressedData(fileIndex, file.uncompressed);
            model->setCompressed(fileIndex, true);
            addPspDecompression(fileIndex);
            parseGenericImage(file.uncompressed, 0, fileIndex, dumbIndex);
        }
        else {
            parseGenericImage(amdImage.mid(file.offset, file.size), 0, fileIndex, dumbIndex);
        }
    }
    else {
        pspAddFileParts(amdImage.mid(file.offset, file.size), file, fileIndex);
    }
}

// Adds the parts of a PSP file that lists them. A part whose header states no size that fits, such as an erased
// one, stays padding
void FfsParser::pspAddFileParts(const UByteArray & data, const PSP_FILE_ITEM & file, const UModelIndex & fileIndex)
{
    const ByteReader reader(data);
    std::vector<AMD_PSP_FILE_PART> parts;
    const UINT32 dataSize = (UINT32)data.size();
    if (pspFileParts(reader, 0, dataSize, parts) == 0)
        return;
    const UString countInfo = usprintf("Number of parts: %u\n", (UINT32)parts.size());
    model->addInfo(fileIndex, countInfo);
    model->addItem(0, Types::PspFile, file.subtype, UString("Part table"), UString(), countInfo, UByteArray(),
                   data.left(parts.front().Offset), UByteArray(), Fixed, fileIndex);
    for (size_t i = 0; i < parts.size(); i++) {
        const UINT32 partOffset = parts[i].Offset;
        const UINT32 maxSize = (i + 1 < parts.size() ? parts[i + 1].Offset : dataSize) - partOffset;
        AMD_PSP_FILE_HEADER header;
        (void)reader.read(partOffset, header);
        UINT32 partSize = 0;
        if (pspPartSize(header) >= AMD_PSP_FILE_HEADER_SIZE && pspPartSize(header) <= maxSize) {
            partSize = (UINT32)pspPartSize(header);
            const UString info = usprintf("Part number: %Xh\n", parts[i].Number) + pspFileHeaderInfo(header);
            model->addItem(partOffset, Types::PspFile, file.subtype, file.name,
                           usprintf("Part %Xh", parts[i].Number), info, UByteArray(),
                           data.mid(partOffset, partSize), UByteArray(), Fixed, fileIndex);
        }
        if (partSize < maxSize)
            addPadding(model, partOffset + partSize, data.mid(partOffset + partSize, maxSize - partSize),
                       fileIndex);
    }
}

// Finds the next PSP file in data of an AMD image that no directory lists: a compressed BIOS binary, whose stream
// ends at the size in front of it, or a signed file, which the next item can cut off. A broken stream ends the
// search for BIOS binaries, as trying one at every offset would take too long
bool FfsParser::pspNextUnlistedFile(const UByteArray & data, const UINT32 dataOffset, const UINT32 start,
                                    PSP_FILE_ITEM & file)
{
    const ByteReader reader(data);
    const UINT32 dataSize = (UINT32)data.size();
    const UINT32 misaligned = ((UINT64)dataOffset + start) % AMD_PSP_FILE_HEADER_SIZE;
    bool searchBinaries = true;
    for (UINT64 i = (UINT64)start + (misaligned ? AMD_PSP_FILE_HEADER_SIZE - misaligned : 0);
         reader.fits(i, AMD_PSP_FILE_HEADER_SIZE); i += AMD_PSP_FILE_HEADER_SIZE) {
        const UINT32 offset = (UINT32)i;
        const UINT32 maxSize = dataSize - offset;
        AMD_PSP_FILE_HEADER header;
        (void)reader.read(i, header);
        if (header.Signature == AMD_PSP_FILE_HEADER_SIGNATURE) {
            const UINT64 size = pspPartSize(header);
            const UINT64 signedEnd = (UINT64)AMD_PSP_FILE_HEADER_SIZE + header.SignedSize;
            if (header.SignedSize == 0 || size < signedEnd || size > signedEnd + AMD_PSP_SIGNATURE_SIZE_RSA4096)
                continue;
            UString info = pspFileHeaderInfo(header);
            if (size > maxSize)
                info +=
                    usprintf("Size in header: %Xh (%u), cut off by the next item\n", (UINT32)size, (UINT32)size);
            file = PSP_FILE_ITEM();
            file.offset = offset;
            file.size = (UINT32)std::min(size, (UINT64)maxSize);
            file.subtype = Subtypes::UnlistedPspFile;
            file.name = UString("Signed PSP file");
            file.info = info;
            return true;
        }
        if (!searchBinaries || (dataOffset + i) % AMD_DIRECTORY_ALIGNMENT != 0)
            continue;
        AMD_COMPRESSED_BIOS_HEADER binaryHeader, onlySize = AMD_COMPRESSED_BIOS_HEADER();
        (void)reader.read(i, binaryHeader);
        const UINT32 binarySize = binaryHeader.CompressedSize;
        onlySize.CompressedSize = binarySize;
        if (binarySize == 0
            || binarySize > maxSize - AMD_PSP_FILE_HEADER_SIZE
            || memcmp(&binaryHeader, &onlySize, sizeof(onlySize)) != 0)
            continue;
        UByteArray uncompressed;
        UINT32 streamSize = 0;
        const USTATUS result =
            zlibDecompress(data.mid(offset + AMD_PSP_FILE_HEADER_SIZE, binarySize), uncompressed, &streamSize);
        if (result != U_SUCCESS || streamSize != binarySize) {
            searchBinaries = false;
            continue;
        }
        file = PSP_FILE_ITEM();
        file.offset = offset;
        file.size = AMD_PSP_FILE_HEADER_SIZE + binarySize;
        file.type = AMD_BIOS_BIN;
        file.biosDirectory = true;
        file.compressed = true;
        file.uncompressed = uncompressed;
        file.subtype = Subtypes::UnlistedPspFile;
        file.name = UString("BIOS binary");
        file.info = usprintf("Compression algorithm: Zlib\nDecompressed size: %Xh (%u)\n",
                             (UINT32)uncompressed.size(), (UINT32)uncompressed.size());
        return true;
    }
    return false;
}

// Adds the bytes of a raw area that are in no item as padding. Between the items of an AMD image or of one of its
// directory regions they can hold PSP files no directory lists
void FfsParser::addRawAreaPadding(const UINT32 offset, const UByteArray & data, const UModelIndex & index)
{
    UINT32 covered = 0;
    if (isAmdContainer(index) && model->type(index) != Types::PspFile) {
        PSP_FILE_ITEM file;
        while (pspNextUnlistedFile(data, offset, covered, file)) {
            if (file.offset > covered)
                addPadding(model, offset + covered, data.mid(covered, file.offset - covered), index);
            const UModelIndex fileIndex =
                model->addItem(offset + file.offset, Types::PspFile, file.subtype, file.name, UString(), file.info,
                               UByteArray(), data.mid(file.offset, file.size), UByteArray(), Fixed, index);
            pspParseFile(data, file, fileIndex);
            covered = file.offset + file.size;
        }
    }
    if (covered < (UINT32)data.size())
        addPadding(model, offset + covered, data.mid(covered), index);
}

// Adds the PSP files in volumes once the volumes are parsed: into the deepest item that holds each, padded
// around. Padding of exactly its range becomes the file. Another item of its range, or one holding it with
// decompressed contents, which already show what the file holds, gets a note about it.
void FfsParser::pspAddDeferredFiles(const UByteArray & amdImage, const UModelIndex & index)
{
    std::vector<PSP_FILE_ITEM> files;
    files.swap(imageState.amd.deferredFiles);
    UINT32 notedOffset = UINT32_MAX, notedSize = 0;
    imageState.amd.insertAnywhere = true;
    for (size_t i = 0; i < files.size(); i++) {
        const PSP_FILE_ITEM & file = files[i];
        const UINT32 base = model->base(index) + file.offset;
        UModelIndex found;
        if (U_SUCCESS != findByRange(base, file.size, index, found)
            || !found.isValid()
            || model->type(found) == Types::PspFile) {
            UModelIndex fileIndex;
            if (U_SUCCESS == pspAddFile(amdImage, file, index, fileIndex))
                parseGaps(model->parent(fileIndex), false, false);
            continue;
        }
        const bool exact = model->base(found) == base && model->fullSize(found) == file.size;
        if (exact && model->type(found) == Types::Padding && model->rowCount(found) == 0) {
            model->setType(found, Types::PspFile);
            model->setSubtype(found, file.subtype);
            model->setName(found, file.name);
            model->setText(found, file.text);
            model->setInfo(found, file.info);
            pspParseFile(amdImage, file, found);
        }
        else if (exact || (model->rowCount(found) > 0 && model->compressed(model->index(0, 0, found)))) {
            if (file.offset != notedOffset || file.size != notedSize) {
                // Parts added after the note start with a line break
                model->addInfoLine(found,
                                   itemSubtypeToUString(Types::PspFile, file.subtype)
                                       + usprintf(" file at offset %Xh: ", file.offset)
                                       + file.name
                                       + UString(", ")
                                       + file.text);
                notedOffset = file.offset;
                notedSize = file.size;
            }
        }
        else {
            UModelIndex fileIndex;
            if (U_SUCCESS == pspAddFile(amdImage, file, index, fileIndex))
                parseGaps(model->parent(fileIndex), false, false);
        }
    }
    imageState.amd.insertAnywhere = false;
}
