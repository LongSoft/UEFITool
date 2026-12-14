/* messagenumbers.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

  The numbers of the messages of formats that have no folder of their own in common/formats yet. Every place in the
 code that adds a message has a number of its own, which messages.md lists too. See MessageFormats in messages.h.
 */

#ifndef MESSAGENUMBERS_H
#define MESSAGENUMBERS_H

#include "messages.h"

// The image as a whole, and limits of the parser
namespace ImageMessages {
enum ImageMessage {
    NestedTooDeep = MessageFormats::Image + 1,
    VolumeTopFileMissing = MessageFormats::Image + 2,
    ParsingFailed = MessageFormats::Image + 3,
    InvariantViolated = MessageFormats::Image + 4,
    InvariantReport = MessageFormats::Image + 5,
    ZeroSizeItem = MessageFormats::Image + 6,
    TooManyRecords = MessageFormats::Image + 7,
    HashInDecompressedData = MessageFormats::Image + 8,
};
}

// Data found by searching raw areas
namespace RawAreaMessages {
enum RawAreaMessage {
    ItemCutShort = MessageFormats::RawArea + 1,
    VolumeFailed = MessageFormats::RawArea + 2,
    IntelMicrocodeFailed = MessageFormats::RawArea + 3,
    AmdMicrocodeFailed = MessageFormats::RawArea + 4,
    BpdtStoreFailed = MessageFormats::RawArea + 5,
    StoreFailed = MessageFormats::RawArea + 6,
    TooMuchPackedData = MessageFormats::RawArea + 7,
};
}

// The brute-force search
namespace BruteForceMessages {
enum BruteForceMessage {
    ItemsFound = MessageFormats::BruteForce + 1,
    Stopped = MessageFormats::BruteForce + 2,
    DetectorStopped = MessageFormats::BruteForce + 3,
    VolumeCutShort = MessageFormats::BruteForce + 4,
    ImageParsingFailed = MessageFormats::BruteForce + 5,
    ExecutableCutShort = MessageFormats::BruteForce + 6,
};
}

// The image builder, not used yet
namespace BuilderMessages {
enum BuilderMessage {
    CapsuleItemsNotSupported = MessageFormats::Builder + 1,
    CapsuleSubtypeUnexpected = MessageFormats::Builder + 2,
    CapsuleImageFailed = MessageFormats::Builder + 3,
    CapsuleTypeUnexpected = MessageFormats::Builder + 4,
    CapsuleTooBig = MessageFormats::Builder + 5,
    CapsuleTooSmall = MessageFormats::Builder + 6,
    CapsuleActionUnexpected = MessageFormats::Builder + 7,
    RegionFailed = MessageFormats::Builder + 8,
    RegionTypeUnknown = MessageFormats::Builder + 9,
    IntelImageTooBig = MessageFormats::Builder + 10,
    IntelImageTooSmall = MessageFormats::Builder + 11,
    IntelImageActionUnexpected = MessageFormats::Builder + 12,
    RawAreaTypeUnexpected = MessageFormats::Builder + 13,
    RawAreaItemFailed = MessageFormats::Builder + 14,
    RawAreaTooBig = MessageFormats::Builder + 15,
    RawAreaTooSmall = MessageFormats::Builder + 16,
    RawAreaActionUnexpected = MessageFormats::Builder + 17,
    PaddingActionUnexpected = MessageFormats::Builder + 18,
    NonUefiDataActionUnexpected = MessageFormats::Builder + 19,
};
}

// Ranges of the flash with stored hashes
namespace ProtectedRangeMessages {
enum ProtectedRangeMessage {
    OutsideImage = MessageFormats::ProtectedRange + 1,
    OffsetSuspicious = MessageFormats::ProtectedRange + 2,
    IbbHashInvalid = MessageFormats::ProtectedRange + 3,
    PostIbbWithoutDxeCore = MessageFormats::ProtectedRange + 4,
    PostIbbWithoutDxeVolume = MessageFormats::ProtectedRange + 5,
    PostIbbAlgorithmUnknown = MessageFormats::ProtectedRange + 6,
    PostIbbHashInvalid = MessageFormats::ProtectedRange + 7,
    AmiV1WithoutDxeCore = MessageFormats::ProtectedRange + 8,
    AmiV1WithoutDxeVolume = MessageFormats::ProtectedRange + 9,
    AmiV1HashInvalid = MessageFormats::ProtectedRange + 10,
    AmiV2HashInvalid = MessageFormats::ProtectedRange + 11,
    AmiV3HashInvalid = MessageFormats::ProtectedRange + 12,
    PhoenixHashInvalid = MessageFormats::ProtectedRange + 13,
    MicrosoftAlgorithmUnknown = MessageFormats::ProtectedRange + 14,
    MicrosoftHashInvalid = MessageFormats::ProtectedRange + 15,
    InsydeHashInvalid = MessageFormats::ProtectedRange + 16,
    WithoutVolumeTopFile = MessageFormats::ProtectedRange + 17,
};
}

// Addresses of the image and the copies of volumes
namespace AddressMessages {
enum AddressMessage {
    LastVtfCompressed = MessageFormats::Address + 1,
    FitPointerMovesImageEnd = MessageFormats::Address + 2,
    VolumeCopies = MessageFormats::Address + 3,
    TeLinkedAtZero = MessageFormats::Address + 4,
    VolumeLinkedElsewhere = MessageFormats::Address + 5,
    TeLinkedUnlikeOthers = MessageFormats::Address + 6,
    TeLinkedElsewhere = MessageFormats::Address + 7,
};
}

// UEFI, Toshiba and AMI capsules
namespace CapsuleMessages {
enum CapsuleMessage {
    UefiHeaderSizeInvalid = MessageFormats::Capsule + 1,
    UefiImageSizeInvalid = MessageFormats::Capsule + 2,
    ToshibaHeaderSizeInvalid = MessageFormats::Capsule + 3,
    ToshibaFullSizeInvalid = MessageFormats::Capsule + 4,
    AmiTooSmall = MessageFormats::Capsule + 5,
    AmiImageOffsetInvalid = MessageFormats::Capsule + 6,
    AmiImageSizeInvalid = MessageFormats::Capsule + 7,
    AptioSigned = MessageFormats::Capsule + 8,
    AptioSigningKeyLeaked = MessageFormats::Capsule + 9,
    AptioRootKeyLeaked = MessageFormats::Capsule + 10,
};
}

// Firmware volumes
namespace VolumeMessages {
enum VolumeMessage {
    CutShortByFreeSpace = MessageFormats::Volume + 1,
    OverlapsNextVolume = MessageFormats::Volume + 2,
    SizeDiffersFromBlockMap = MessageFormats::Volume + 3,
    SmallerThanHeader = MessageFormats::Volume + 4,
    HeaderTooBig = MessageFormats::Volume + 5,
    ExtendedHeaderTooBig = MessageFormats::Volume + 6,
    HeaderLengthTooSmall = MessageFormats::Volume + 7,
    HeaderLengthOdd = MessageFormats::Volume + 8,
    FileSystemUnknown = MessageFormats::Volume + 9,
    HeaderChecksumInvalid = MessageFormats::Volume + 10,
    AlignmentWithoutCapability = MessageFormats::Volume + 11,
    Unaligned = MessageFormats::Volume + 12,
    RevisionUnknown = MessageFormats::Volume + 13,
    NonUefiDataInFreeSpace = MessageFormats::Volume + 14,
    FfsVersionUnknown = MessageFormats::Volume + 15,
};
}

// Files of firmware volumes
namespace FileMessages {
enum FileMessage {
    SizeInvalid = MessageFormats::File + 1,
    HeaderFailed = MessageFormats::File + 2,
    FilesNotAligned = MessageFormats::File + 3,
    AlignmentBytesUnexpected = MessageFormats::File + 4,
    DuplicateGuid = MessageFormats::File + 5,
    TooManyPadFileGuids = MessageFormats::File + 6,
    Unaligned = MessageFormats::File + 7,
    AlignmentAboveVolume = MessageFormats::File + 8,
    HeaderChecksumInvalid = MessageFormats::File + 9,
    DataChecksumInvalid = MessageFormats::File + 10,
    TailInvalid = MessageFormats::File + 11,
    TypeUnknown = MessageFormats::File + 12,
    TooSmallForTail = MessageFormats::File + 13,
    EmptyWithDataChecksum = MessageFormats::File + 14,
    NonUefiDataInPadFile = MessageFormats::File + 15,
};
}

// Sections of files
namespace SectionMessages {
enum SectionMessage {
    NonUefiData = MessageFormats::Section + 1,
    HeaderFailed = MessageFormats::Section + 2,
    AlignmentBytesUnexpected = MessageFormats::Section + 3,
    TypeUnknown = MessageFormats::Section + 4,
    GuidedSigned = MessageFormats::Section + 5,
    GuidedKeyLeaked = MessageFormats::Section + 6,
    Crc32WithoutAuthStatus = MessageFormats::Section + 7,
    CompressedWithoutProcessing = MessageFormats::Section + 8,
    SignedWithoutProcessing = MessageFormats::Section + 9,
    SignedDataOffsetInvalid = MessageFormats::Section + 10,
    Crc32Invalid = MessageFormats::Section + 11,
    CertificateTypeUnknown = MessageFormats::Section + 12,
    CertificateSubtypeUnknown = MessageFormats::Section + 13,
    UnknownGuidNeedsProcessing = MessageFormats::Section + 14,
    AmdZlibSizeInvalid = MessageFormats::Section + 15,
    CompressedUnpackFailed = MessageFormats::Section + 16,
    CompressedSizeDiffers = MessageFormats::Section + 17,
    CompressedAlgorithmUnclear = MessageFormats::Section + 18,
    CompressedDataEmpty = MessageFormats::Section + 19,
    TianoUnpackFailed = MessageFormats::Section + 20,
    TianoAlgorithmUnclear = MessageFormats::Section + 21,
    LzmaUnpackFailed = MessageFormats::Section + 22,
    Lzmaf86UnpackFailed = MessageFormats::Section + 23,
    GzipUnpackFailed = MessageFormats::Section + 24,
    ZlibUnpackFailed = MessageFormats::Section + 25,
    BrotliUnpackFailed = MessageFormats::Section + 26,
    GuidedDataEmpty = MessageFormats::Section + 27,
    GuidedNotProcessed = MessageFormats::Section + 28,
    AprioriSizeInvalid = MessageFormats::Section + 29,
};
}

// Dependency expressions
namespace DepexMessages {
enum DepexMessage {
    TooShort = MessageFormats::Depex + 1,
    BeforeTooLong = MessageFormats::Depex + 2,
    BeforeWithoutEnd = MessageFormats::Depex + 3,
    AfterTooLong = MessageFormats::Depex + 4,
    AfterWithoutEnd = MessageFormats::Depex + 5,
    SorTooShort = MessageFormats::Depex + 6,
    BeforeMisplaced = MessageFormats::Depex + 7,
    AfterMisplaced = MessageFormats::Depex + 8,
    SorMisplaced = MessageFormats::Depex + 9,
    PushTooShort = MessageFormats::Depex + 10,
    OpcodesAfterEnd = MessageFormats::Depex + 11,
    OpcodeUnknown = MessageFormats::Depex + 12,
};
}

// PE32 and TE executables
namespace PeMessages {
enum PeMessage {
    SmallerThanDosHeader = MessageFormats::Pe + 1,
    LegacyOptionRom = MessageFormats::Pe + 2,
    DosSignatureInvalid = MessageFormats::Pe + 3,
    DosHeaderInvalid = MessageFormats::Pe + 4,
    PeSignatureInvalid = MessageFormats::Pe + 5,
    PeHeaderInvalid = MessageFormats::Pe + 6,
    OptionalHeaderInvalid = MessageFormats::Pe + 7,
    OptionalHeaderSignatureInvalid = MessageFormats::Pe + 8,
    SmallerThanTeHeader = MessageFormats::Pe + 9,
    TeSignatureInvalid = MessageFormats::Pe + 10,
};
}

// NSDB stores of default settings
namespace NsdbMessages {
enum NsdbMessage {
    RecordInvalid = MessageFormats::Nsdb + 1,
};
}

// NVRAM volumes
namespace NvramMessages {
enum NvramMessage {
    MicrocodeUnreadable = MessageFormats::Nvram + 1,
    VolumeCutShort = MessageFormats::Nvram + 2,
    VolumeUnreadable = MessageFormats::Nvram + 3,
};
}

// VSS and VSS2 stores
namespace VssMessages {
enum VssMessage {
    SizeInvalid = MessageFormats::Vss + 1,
    Unreadable = MessageFormats::Vss + 2,
    Vss2SizeInvalid = MessageFormats::Vss + 3,
    Vss2Unreadable = MessageFormats::Vss + 4,
};
}

// Fault tolerant write stores
namespace FtwMessages {
enum FtwMessage {
    SizeUnknown = MessageFormats::Ftw + 1,
    RunsPastVolume = MessageFormats::Ftw + 2,
    CutShort = MessageFormats::Ftw + 3,
    Unreadable = MessageFormats::Ftw + 4,
};
}

// SLIC public keys and markers
namespace SlicMessages {
enum SlicMessage {
    PubkeyUnreadable = MessageFormats::Slic + 1,
    MarkerUnreadable = MessageFormats::Slic + 2,
};
}

// Intel images and their flash descriptor
namespace IntelImageMessages {
enum IntelImageMessage {
    TooSmall = MessageFormats::IntelImage + 1,
    MasterBaseInvalid = MessageFormats::IntelImage + 2,
    RegionBaseInvalid = MessageFormats::IntelImage + 3,
    ComponentBaseInvalid = MessageFormats::IntelImage + 4,
    RegionOutsideImage = MessageFormats::IntelImage + 5,
    GigabyteBiosRegionUnknown = MessageFormats::IntelImage + 6,
    BiosRegionMissing = MessageFormats::IntelImage + 7,
    RegionOverlapsDescriptor = MessageFormats::IntelImage + 8,
    RegionsOverlap = MessageFormats::IntelImage + 9,
    GigabyteBiosRegionEmpty = MessageFormats::IntelImage + 10,
    TopSwapBlockEmpty = MessageFormats::IntelImage + 11,
    BackupCopyDiffers = MessageFormats::IntelImage + 12,
    HashInvalid = MessageFormats::IntelImage + 13,
    VersionUnknown = MessageFormats::IntelImage + 14,
    VsccTableTooBig = MessageFormats::IntelImage + 15,
    FlashChipUnknown = MessageFormats::IntelImage + 16,
    RegionTypeUnknown = MessageFormats::IntelImage + 17,
};
}

// $IMD directories
namespace ImdMessages {
enum ImdMessage {
    PropertiesTooBig = MessageFormats::Imd + 1,
    RecordTooBig = MessageFormats::Imd + 2,
};
}

// Intel microcode
namespace MicrocodeMessages {
enum MicrocodeMessage {
    ChecksumInvalid = MessageFormats::Microcode + 1,
    ExtendedHeaderUnknown = MessageFormats::Microcode + 2,
};
}

// The firmware interface table
namespace FitMessages {
enum FitMessage {
    AreaEmpty = MessageFormats::Fit + 1,
    TableTooBig = MessageFormats::Fit + 2,
    HeaderSizeZero = MessageFormats::Fit + 3,
    ChecksumInvalidBitClear = MessageFormats::Fit + 4,
    ChecksumInvalid = MessageFormats::Fit + 5,
    HeaderTypeInvalid = MessageFormats::Fit + 6,
    SeveralKeyManifests = MessageFormats::Fit + 7,
    SeveralBootPolicies = MessageFormats::Fit + 8,
    SecondHeader = MessageFormats::Fit + 9,
    EntryMissing = MessageFormats::Fit + 10,
    EntryOutsideImage = MessageFormats::Fit + 11,
    CandidateTooSmall = MessageFormats::Fit + 12,
    CandidateNotReferenced = MessageFormats::Fit + 13,
};
}

// Intel authenticated code modules
namespace AcmMessages {
enum AcmMessage {
    HeaderVersionUnknown = MessageFormats::Acm + 1,
    SubtypeUnknown = MessageFormats::Acm + 2,
    InformationTableUnreadable = MessageFormats::Acm + 3,
    TooSmallForXmss = MessageFormats::Acm + 4,
    Unreadable = MessageFormats::Acm + 5,
};
}

// What Boot Guard's ACM and manifests share
namespace BootGuardMessages {
enum BootGuardMessage {
    AcmWithoutKeyManifest = MessageFormats::BootGuard + 1,
    KeyManifestWithoutBootPolicy = MessageFormats::BootGuard + 2,
    ManifestSignatureInvalid = MessageFormats::BootGuard + 3,
    BootPolicyKeyHashDiffers = MessageFormats::BootGuard + 4,
    KeyLeaked = MessageFormats::BootGuard + 5,
};
}

// Boot Guard key manifests
namespace KeyManifestMessages {
enum KeyManifestMessage {
    WithoutHashes = MessageFormats::KeyManifest + 1,
    Unreadable = MessageFormats::KeyManifest + 2,
};
}

// Boot Guard boot policies
namespace BootPolicyMessages {
enum BootPolicyMessage {
    V1WithoutIbbSegments = MessageFormats::BootPolicy + 1,
    V2WithoutIbbHashes = MessageFormats::BootPolicy + 2,
    V2WithoutIbbSegments = MessageFormats::BootPolicy + 3,
    Unreadable = MessageFormats::BootPolicy + 4,
};
}

// Platform boot policies
namespace PlatformBootPolicyMessages {
enum PlatformBootPolicyMessage {
    KeyHashDiffers = MessageFormats::PlatformBootPolicy + 1,
    TooBig = MessageFormats::PlatformBootPolicy + 2,
    ElementTooBig = MessageFormats::PlatformBootPolicy + 3,
};
}

// FASR manifests
namespace FasrMessages {
enum FasrMessage {
    ManifestTooBig = MessageFormats::Fasr + 1,
    EventTooBig = MessageFormats::Fasr + 2,
    EventHashesUnknown = MessageFormats::Fasr + 3,
    EventDataTooBig = MessageFormats::Fasr + 4,
    PcrValueTooBig = MessageFormats::Fasr + 5,
    PcrHashesUnknown = MessageFormats::Fasr + 6,
    PcrValueDiffers = MessageFormats::Fasr + 7,
};
}

// Intel FSP boot manifests
namespace FspMessages {
enum FspMessage {
    FspTHashInvalid = MessageFormats::Fsp + 1,
    ManifestSignatureInvalid = MessageFormats::Fsp + 2,
};
}

// Intel ME regions
namespace MeMessages {
enum MeMessage {
    RegionEmpty = MessageFormats::Me + 1,
    ManifestKeyLeaked = MessageFormats::Me + 2,
    TooSmallForBypassVector = MessageFormats::Me + 3,
    TooSmallForIfwi16 = MessageFormats::Me + 4,
    TooSmallForIfwi17 = MessageFormats::Me + 5,
    FormatUnknown = MessageFormats::Me + 6,
};
}

// The partition table of ME regions
namespace FptMessages {
enum FptMessage {
    TooSmallForHeader = MessageFormats::Fpt + 1,
    TooManyEntries = MessageFormats::Fpt + 2,
    TooSmallForTable = MessageFormats::Fpt + 3,
    TableFillsRegion = MessageFormats::Fpt + 4,
    PartitionOverlapsTable = MessageFormats::Fpt + 5,
    PartitionOutsideImage = MessageFormats::Fpt + 6,
    PartitionTooBig = MessageFormats::Fpt + 7,
    PartitionCrossesEnd = MessageFormats::Fpt + 8,
    PartitionInsideAnother = MessageFormats::Fpt + 9,
    PartitionsOverlap = MessageFormats::Fpt + 10,
};
}

// IFWI layouts of ME regions
namespace IfwiMessages {
enum IfwiMessage {
    V16TooSmall = MessageFormats::Ifwi + 1,
    V16PartitionOverlapsHeader = MessageFormats::Ifwi + 2,
    V16PartitionOutsideImage = MessageFormats::Ifwi + 3,
    V16PartitionTooBig = MessageFormats::Ifwi + 4,
    V16PartitionInsideAnother = MessageFormats::Ifwi + 5,
    V16PartitionsOverlap = MessageFormats::Ifwi + 6,
    V17TooSmall = MessageFormats::Ifwi + 7,
    V17PartitionOverlapsHeader = MessageFormats::Ifwi + 8,
    V17PartitionOutsideImage = MessageFormats::Ifwi + 9,
    V17PartitionTooBig = MessageFormats::Ifwi + 10,
    V17PartitionInsideAnother = MessageFormats::Ifwi + 11,
    V17PartitionsOverlap = MessageFormats::Ifwi + 12,
};
}

// Boot partition descriptor tables
namespace BpdtMessages {
enum BpdtMessage {
    StoreSizeInvalid = MessageFormats::Bpdt + 1,
    TooSmallForHeader = MessageFormats::Bpdt + 2,
    TooManyEntries = MessageFormats::Bpdt + 3,
    TooSmallForTable = MessageFormats::Bpdt + 4,
    PartitionOverlapsTable = MessageFormats::Bpdt + 5,
    PartitionOutsideImage = MessageFormats::Bpdt + 6,
    PartitionTooBig = MessageFormats::Bpdt + 7,
    PartitionInsideAnother = MessageFormats::Bpdt + 8,
    PartitionsOverlap = MessageFormats::Bpdt + 9,
    EntryTypeUnknown = MessageFormats::Bpdt + 10,
};
}

// Code partition directories
namespace CpdMessages {
enum CpdMessage {
    TooSmallForRev1Header = MessageFormats::Cpd + 1,
    TooSmallForRev2Header = MessageFormats::Cpd + 2,
    HeaderVersionUnknown = MessageFormats::Cpd + 3,
    TooSmallForTable = MessageFormats::Cpd + 4,
    SizeDiffersFromMetadata = MessageFormats::Cpd + 5,
    MetadataWithoutCode = MessageFormats::Cpd + 6,
    PartitionOverlapsTable = MessageFormats::Cpd + 7,
    PartitionOutsideImage = MessageFormats::Cpd + 8,
    CompressedWithoutMetadata = MessageFormats::Cpd + 9,
    PartitionTooBig = MessageFormats::Cpd + 10,
    PartitionInsideAnother = MessageFormats::Cpd + 11,
    PartitionsOverlap = MessageFormats::Cpd + 12,
    ManifestUnreadable = MessageFormats::Cpd + 13,
    ManifestKeyLeaked = MessageFormats::Cpd + 14,
    PartitionTypeUnknown = MessageFormats::Cpd + 15,
    PartitionSplit = MessageFormats::Cpd + 16,
    ModuleUnpackFailed = MessageFormats::Cpd + 17,
    ModuleDataEmpty = MessageFormats::Cpd + 18,
    ModuleSizeDiffers = MessageFormats::Cpd + 19,
    ModuleHashInvalid = MessageFormats::Cpd + 20,
    ExtensionHashTooBig = MessageFormats::Cpd + 21,
    ExtensionTypeUnknown = MessageFormats::Cpd + 22,
};
}

// Code partitions of ME 6 to 10
namespace MeCodeMessages {
enum MeCodeMessage {
    ModuleTooBig = MessageFormats::MeCode + 1,
    ModuleInsideAnother = MessageFormats::MeCode + 2,
    PartitionHashInvalid = MessageFormats::MeCode + 3,
    ModuleHashInvalid = MessageFormats::MeCode + 4,
    ModuleUnpackFailed = MessageFormats::MeCode + 5,
    ModuleDataEmpty = MessageFormats::MeCode + 6,
    UpdatePartitionHashInvalid = MessageFormats::MeCode + 7,
};
}

// AMD images and their embedded firmware structure
namespace AmdImageMessages {
enum AmdImageMessage {
    EmbeddedFirmwareTooSmall = MessageFormats::AmdImage + 1,
    EmbeddedFirmwareAlreadyParsed = MessageFormats::AmdImage + 2,
    PspDirectoryInvalid = MessageFormats::AmdImage + 3,
    BiosDirectoryInvalid = MessageFormats::AmdImage + 4,
    EmbeddedFirmwareIncomplete = MessageFormats::AmdImage + 5,
};
}

// AMD PSP and BIOS directories
namespace PspMessages {
enum PspMessage {
    ItemOutsideImage = MessageFormats::Psp + 1,
    ItemAlreadyAdded = MessageFormats::Psp + 2,
    ItemOverlapsHeader = MessageFormats::Psp + 3,
    ItemNestedTooDeep = MessageFormats::Psp + 4,
    ItemInsideAnother = MessageFormats::Psp + 5,
    ItemsOverlap = MessageFormats::Psp + 6,
    IshChecksumInvalid = MessageFormats::Psp + 7,
    IshTargetUnknown = MessageFormats::Psp + 8,
    IshDirectoryFailed = MessageFormats::Psp + 9,
    IshDirectoryOutsideImage = MessageFormats::Psp + 10,
    ComboDirectoryFailed = MessageFormats::Psp + 11,
    ComboDirectoryOutsideImage = MessageFormats::Psp + 12,
    BiosFileLocationInvalid = MessageFormats::Psp + 13,
    BiosBinaryMissing = MessageFormats::Psp + 14,
    BiosFileFailed = MessageFormats::Psp + 15,
    PspFileLocationInvalid = MessageFormats::Psp + 16,
    EmbeddedFirmwareMissing = MessageFormats::Psp + 17,
    PspFileFailed = MessageFormats::Psp + 18,
    DirectoryOffsetInvalid = MessageFormats::Psp + 19,
    DirectoryOutsideImage = MessageFormats::Psp + 20,
    DirectoryNestedTooDeep = MessageFormats::Psp + 21,
    DirectoryMissing = MessageFormats::Psp + 22,
    CookieUnsupported = MessageFormats::Psp + 23,
    HeaderUnexpected = MessageFormats::Psp + 24,
    FixedHeaderOutsideImage = MessageFormats::Psp + 25,
    HeaderOutsideImage = MessageFormats::Psp + 26,
    TableOutsideImage = MessageFormats::Psp + 27,
    TableChecksumInvalid = MessageFormats::Psp + 28,
    RegionOutsideImage = MessageFormats::Psp + 29,
    RegionOverlapsVolume = MessageFormats::Psp + 30,
    DirectoryUnknown = MessageFormats::Psp + 31,
    HpDirectoryCopy = MessageFormats::Psp + 32,
    FileWithoutSize = MessageFormats::Psp + 33,
    FileUnpackFailed = MessageFormats::Psp + 34,
    DirectoryNotListed = MessageFormats::Psp + 35,
};
}

// AMI's keys and hash files
namespace AmiMessages {
enum AmiMessage {
    FirmwareKeyLeaked = MessageFormats::Ami + 1,
    HashFileUnknown = MessageFormats::Ami + 2,
};
}

// AMI's NVAR stores
namespace NvarMessages {
enum NvarMessage {
    GuidStoreTooBig = MessageFormats::Nvar + 1,
    FileUnreadable = MessageFormats::Nvar + 2,
    StoreUnreadable = MessageFormats::Nvar + 3,
};
}

// Insyde's smaller formats
namespace InsydeMessages {
enum InsydeMessage {
    MeRecoveryHashInvalid = MessageFormats::Insyde + 1,
    SoftwareListUnpackFailed = MessageFormats::Insyde + 2,
};
}

// Insyde FDC stores
namespace FdcMessages {
enum FdcMessage {
    Unreadable = MessageFormats::Fdc + 1,
};
}

// Insyde flash device maps
namespace FdmMessages {
enum FdmMessage {
    EntryFormatUnknown = MessageFormats::Fdm + 1,
    EntryAttributesUnknown = MessageFormats::Fdm + 2,
    RevisionUnknown = MessageFormats::Fdm + 3,
};
}

// Phoenix flash maps and hash files
namespace PhoenixMessages {
enum PhoenixMessage {
    HashFileSizeDiffers = MessageFormats::Phoenix + 1,
    HashFileUnknown = MessageFormats::Phoenix + 2,
    HashFileLayoutUnclear = MessageFormats::Phoenix + 3,
    FlashMapVariableUnreadable = MessageFormats::Phoenix + 4,
    FlashMapUnreadable = MessageFormats::Phoenix + 5,
};
}

// Phoenix EVSA stores
namespace EvsaMessages {
enum EvsaMessage {
    GuidAndNameInvalid = MessageFormats::Evsa + 1,
    GuidInvalid = MessageFormats::Evsa + 2,
    NameInvalid = MessageFormats::Evsa + 3,
    Unreadable = MessageFormats::Evsa + 4,
};
}

// Phoenix CMDB stores
namespace CmdbMessages {
enum CmdbMessage {
    SizeInvalid = MessageFormats::Cmdb + 1,
    Unreadable = MessageFormats::Cmdb + 2,
};
}

// Dell hash tables and signatures
namespace DellMessages {
enum DellMessage {
    SignatureInvalid = MessageFormats::Dell + 1,
    MeRangeHashInvalid = MessageFormats::Dell + 2,
    RangeHashInvalid = MessageFormats::Dell + 3,
};
}

// Dell DVAR stores
namespace DvarMessages {
enum DvarMessage {
    EntryStateUnknown = MessageFormats::Dvar + 1,
    EntryFlagsUnknown = MessageFormats::Dvar + 2,
    EntryTypeUnknown = MessageFormats::Dvar + 3,
    NamespaceGuidInvalid = MessageFormats::Dvar + 4,
};
}

// HP tables, signatures and the backup of the boot block
namespace HpMessages {
enum HpMessage {
    RomLayoutWithoutEnd = MessageFormats::Hp + 1,
    RangeTableSignatureInvalid = MessageFormats::Hp + 2,
    RangeSignatureInvalid = MessageFormats::Hp + 3,
    BootBlockUnpackFailed = MessageFormats::Hp + 4,
    SignaturePageHashUnknown = MessageFormats::Hp + 5,
    BootBlockSignatureInvalid = MessageFormats::Hp + 6,
};
}

// Lenovo LENV stores
namespace LenvMessages {
enum LenvMessage {
    ChecksumInvalid = MessageFormats::Lenv + 1,
    RecordTooBig = MessageFormats::Lenv + 2,
    RecordCountDiffers = MessageFormats::Lenv + 3,
};
}

// Apple SysF stores
namespace SysfMessages {
enum SysfMessage {
    Unreadable = MessageFormats::Sysf + 1,
};
}

// Sony pictures
namespace SonyMessages {
enum SonyMessage {
    PictureChecksumInvalid = MessageFormats::Sony + 1,
};
}

// Fujitsu's packed data
namespace FujitsuMessages {
enum FujitsuMessage {
    UnpackFailed = MessageFormats::Fujitsu + 1,
};
}

// Firmware of controllers
namespace ControllerMessages {
enum ControllerMessage {
    EneSignatureInvalid = MessageFormats::Controller + 1,
    HpSignatureInvalid = MessageFormats::Controller + 2,
    SmscSignatureInvalid = MessageFormats::Controller + 3,
    MicrochipCodeChecksumInvalid = MessageFormats::Controller + 4,
    MicrochipHeaderHashInvalid = MessageFormats::Controller + 5,
    MicrochipCodeHashInvalid = MessageFormats::Controller + 6,
    MicrochipHeaderSignatureInvalid = MessageFormats::Controller + 7,
    MicrochipCodeSignatureInvalid = MessageFormats::Controller + 8,
    KeyboardCodeChecksumInvalid = MessageFormats::Controller + 9,
    InsydeChecksumInvalid = MessageFormats::Controller + 10,
    TiConfigurationHashInvalid = MessageFormats::Controller + 11,
    TiHeaderHashInvalid = MessageFormats::Controller + 12,
    TiConfigurationBlockHashInvalid = MessageFormats::Controller + 13,
    AmdImcChecksumInvalid = MessageFormats::Controller + 14,
    AmdPromontoryChecksumInvalid = MessageFormats::Controller + 15,
    NuvotonChecksumInvalid = MessageFormats::Controller + 16,
    AsusChecksumInvalid = MessageFormats::Controller + 17,
    AsusHashInvalid = MessageFormats::Controller + 18,
    AsusSignatureInvalid = MessageFormats::Controller + 19,
    HuaweiAreaHashInvalid = MessageFormats::Controller + 20,
    HuaweiSignatureInvalid = MessageFormats::Controller + 21,
    HuaweiHashInvalid = MessageFormats::Controller + 22,
};
}

#endif // MESSAGENUMBERS_H
