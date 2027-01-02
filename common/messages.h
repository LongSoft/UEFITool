/* messages.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The messages about an image, which the parsers and the builder keep for their caller.
 */

#ifndef MESSAGES_H
#define MESSAGES_H

#include <vector>

#include "basetypes.h"
#include "treemodel.h"
#include "ustring.h"

namespace MessageLevels {
enum MessageLevel {
    Info,    // A fact about the image, nothing is wrong
    Warning, // Something unusual, or something the parser doesn't know or can't check
    Error,   // Data that contradicts itself or its format
};
}

// Every format has a block of message numbers, and letters that stand for it in front of them, see messages.cpp.
// Programs that read the output rely on the letters and on the numbers within a block. So new messages get the
// next free number, and from version 1.0.0 on the number of a removed one isn't used again
#define MESSAGES_PER_FORMAT 1000

namespace MessageFormats {
enum MessageFormat {
    Image = 1 * MESSAGES_PER_FORMAT,
    RawArea = 2 * MESSAGES_PER_FORMAT,
    BruteForce = 3 * MESSAGES_PER_FORMAT,
    Builder = 4 * MESSAGES_PER_FORMAT,
    ProtectedRange = 5 * MESSAGES_PER_FORMAT,
    Address = 6 * MESSAGES_PER_FORMAT,
    Capsule = 7 * MESSAGES_PER_FORMAT,
    Volume = 8 * MESSAGES_PER_FORMAT,
    File = 9 * MESSAGES_PER_FORMAT,
    Section = 10 * MESSAGES_PER_FORMAT,
    Depex = 11 * MESSAGES_PER_FORMAT,
    Pe = 12 * MESSAGES_PER_FORMAT,
    Nsdb = 13 * MESSAGES_PER_FORMAT,
    Nvram = 14 * MESSAGES_PER_FORMAT,
    Vss = 15 * MESSAGES_PER_FORMAT,
    Ftw = 16 * MESSAGES_PER_FORMAT,
    IntelImage = 18 * MESSAGES_PER_FORMAT,
    Imd = 19 * MESSAGES_PER_FORMAT,
    Microcode = 20 * MESSAGES_PER_FORMAT,
    Fit = 21 * MESSAGES_PER_FORMAT,
    Acm = 22 * MESSAGES_PER_FORMAT,
    BootGuard = 23 * MESSAGES_PER_FORMAT,
    KeyManifest = 24 * MESSAGES_PER_FORMAT,
    BootPolicy = 25 * MESSAGES_PER_FORMAT,
    PlatformBootPolicy = 26 * MESSAGES_PER_FORMAT,
    Fasr = 27 * MESSAGES_PER_FORMAT,
    Fsp = 28 * MESSAGES_PER_FORMAT,
    Pfr = 29 * MESSAGES_PER_FORMAT,
    Me = 30 * MESSAGES_PER_FORMAT,
    Fpt = 31 * MESSAGES_PER_FORMAT,
    Ifwi = 32 * MESSAGES_PER_FORMAT,
    Bpdt = 33 * MESSAGES_PER_FORMAT,
    Cpd = 34 * MESSAGES_PER_FORMAT,
    MeCode = 35 * MESSAGES_PER_FORMAT,
    AmdImage = 36 * MESSAGES_PER_FORMAT,
    Psp = 37 * MESSAGES_PER_FORMAT,
    Ami = 38 * MESSAGES_PER_FORMAT,
    Nvar = 39 * MESSAGES_PER_FORMAT,
    Insyde = 40 * MESSAGES_PER_FORMAT,
    Fdc = 41 * MESSAGES_PER_FORMAT,
    Fdm = 42 * MESSAGES_PER_FORMAT,
    Phoenix = 43 * MESSAGES_PER_FORMAT,
    Evsa = 44 * MESSAGES_PER_FORMAT,
    Cmdb = 45 * MESSAGES_PER_FORMAT,
    Dell = 46 * MESSAGES_PER_FORMAT,
    Dvar = 47 * MESSAGES_PER_FORMAT,
    Hp = 48 * MESSAGES_PER_FORMAT,
    Lenv = 49 * MESSAGES_PER_FORMAT,
    Sysf = 50 * MESSAGES_PER_FORMAT,
    Sony = 51 * MESSAGES_PER_FORMAT,
    Fujitsu = 52 * MESSAGES_PER_FORMAT,
    Controller = 53 * MESSAGES_PER_FORMAT,
    Microchip = 54 * MESSAGES_PER_FORMAT,
    Pcd = 55 * MESSAGES_PER_FORMAT,
    Picture = 56 * MESSAGES_PER_FORMAT,
    Absolute = 57 * MESSAGES_PER_FORMAT,
    Ppam = 58 * MESSAGES_PER_FORMAT,
    Cbfs = 59 * MESSAGES_PER_FORMAT,
    BiosGuard = 60 * MESSAGES_PER_FORMAT,
    CseFs = 61 * MESSAGES_PER_FORMAT,
    Slic = 62 * MESSAGES_PER_FORMAT,
    Vboot = 63 * MESSAGES_PER_FORMAT,
    Qualcomm = 64 * MESSAGES_PER_FORMAT,
    Var2 = 65 * MESSAGES_PER_FORMAT,
    Tcpa = 66 * MESSAGES_PER_FORMAT,
    AmiPackage = 67 * MESSAGES_PER_FORMAT,
};
}

// The numbers of the messages of the parser's core and of some formats. The other formats keep theirs in their
// headers. Every place in the code that adds a message has a number of its own, which messages.md or the document
// of the format lists too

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
    VolumeNotCovered = MessageFormats::Image + 9,
    UncoveredRoomForFile = MessageFormats::Image + 10,
    ExecutablesNextToVariables = MessageFormats::Image + 11,
    OtherVolumesNotCovered = MessageFormats::Image + 12,
    ResumeModules = MessageFormats::Image + 13,
    HashesNotSigned = MessageFormats::Image + 14,
    SampleWanted = MessageFormats::Image + 15,
    TooManyItems = MessageFormats::Image + 16,
    TooManyMessages = MessageFormats::Image + 17,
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
    TooMuchPackedData = MessageFormats::RawArea + 7,
    TooMuchUnpackedData = MessageFormats::RawArea + 8,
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

// Ranges of the flash with stored hashes
namespace ProtectedRangeMessages {
enum ProtectedRangeMessage {
    OutsideImage = MessageFormats::ProtectedRange + 1,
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
    BsisAlgorithmUnknown = MessageFormats::ProtectedRange + 18,
    BsisHashInvalid = MessageFormats::ProtectedRange + 19,
    SecondIbbHashInvalid = MessageFormats::ProtectedRange + 20,
    TooMuchToHash = MessageFormats::ProtectedRange + 21,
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
    TooManyIbbLoaders = MessageFormats::Address + 8,
};
}

// NVRAM volumes
namespace NvramMessages {
enum NvramMessage {
    VolumeCutShort = MessageFormats::Nvram + 2,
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

// Intel ME regions
namespace MeMessages {
enum MeMessage {
    RegionEmpty = MessageFormats::Me + 1,
    ManifestKeyLeaked = MessageFormats::Me + 2,
    TooSmallForBypassVector = MessageFormats::Me + 3,
    TooSmallForIfwi16 = MessageFormats::Me + 4,
    TooSmallForIfwi17 = MessageFormats::Me + 5,
    FormatUnknown = MessageFormats::Me + 6,
    ManifestSignatureInvalid = MessageFormats::Me + 7,
    ManifestXmssSignatureInvalid = MessageFormats::Me + 8,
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
    V17ChecksumInvalid = MessageFormats::Ifwi + 13,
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
    ChecksumInvalid = MessageFormats::Bpdt + 11,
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
    MetadataHashInvalid = MessageFormats::Cpd + 23,
    StoredModuleHashInvalid = MessageFormats::Cpd + 24,
    BootPolicyHashInvalid = MessageFormats::Cpd + 25,
    DefaultFilesHashInvalid = MessageFormats::Cpd + 26,
    VersionChecksumInvalid = MessageFormats::Cpd + 27,
    ChecksumInvalid = MessageFormats::Cpd + 28,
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
    HuffmanModuleNotUnpacked = MessageFormats::MeCode + 8,
    ChunkSizeUnknown = MessageFormats::MeCode + 9,
    GluePartitionCut = MessageFormats::MeCode + 10,
    ModuleNotLzma = MessageFormats::MeCode + 11,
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
    FileSignatureInvalid = MessageFormats::Psp + 36,
    KeySignatureInvalid = MessageFormats::Psp + 37,
    BiosSignatureInvalid = MessageFormats::Psp + 38,
    ApcbChecksumInvalid = MessageFormats::Psp + 39,
    SignedFileUnpackFailed = MessageFormats::Psp + 40,
    TooManyEntries = MessageFormats::Psp + 41,
};
}

// AMI's keys and hash files
namespace AmiMessages {
enum AmiMessage {
    FirmwareKeyLeaked = MessageFormats::Ami + 1,
    HashFileUnknown = MessageFormats::Ami + 2,
    CapsuleSigningKeyLeaked = MessageFormats::Ami + 3,
    CapsuleRootKeyLeaked = MessageFormats::Ami + 4,
    HashedAreaChanged = MessageFormats::Ami + 5,
    UncheckedAreaChanged = MessageFormats::Ami + 6,
};
}

// Insyde's smaller formats
namespace InsydeMessages {
enum InsydeMessage {
    MeRecoveryHashInvalid = MessageFormats::Insyde + 1,
    SoftwareListUnpackFailed = MessageFormats::Insyde + 2,
    ListedKeyLeaked = MessageFormats::Insyde + 3,
};
}

// Phoenix flash maps, hash files and the files, variables and blocks of older firmware
namespace PhoenixMessages {
enum PhoenixMessage {
    HashFileSizeDiffers = MessageFormats::Phoenix + 1,
    HashFileUnknown = MessageFormats::Phoenix + 2,
    HashFileLayoutUnclear = MessageFormats::Phoenix + 3,
    FlashMapVariableUnreadable = MessageFormats::Phoenix + 4,
    FlashMapUnreadable = MessageFormats::Phoenix + 5,
    UpdateKeyLeaked = MessageFormats::Phoenix + 6,
    FileChecksumInvalid = MessageFormats::Phoenix + 7,
    VariableStoreChecksumInvalid = MessageFormats::Phoenix + 8,
    VariableChecksumInvalid = MessageFormats::Phoenix + 9,
    BlockDirectoryChecksumInvalid = MessageFormats::Phoenix + 10,
    BlocksChecksumInvalid = MessageFormats::Phoenix + 11,
};
}

// Dell hash tables, signatures and Wi-Fi firmware
namespace DellMessages {
enum DellMessage {
    SignatureInvalid = MessageFormats::Dell + 1,
    MeRangeHashInvalid = MessageFormats::Dell + 2,
    RangeHashInvalid = MessageFormats::Dell + 3,
    WlanFirmwareUnpackFailed = MessageFormats::Dell + 4,
    VolumeHashesMatchNothing = MessageFormats::Dell + 5,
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
    VersionBlockChecksumInvalid = MessageFormats::Hp + 7,
    HashTableHashInvalid = MessageFormats::Hp + 8,
    HashTableHssSignatureInvalid = MessageFormats::Hp + 9,
    HashTableRsaSignatureInvalid = MessageFormats::Hp + 10,
    VolumeSignatureInvalid = MessageFormats::Hp + 11,
    BootCopySignatureInvalid = MessageFormats::Hp + 12,
    VolumeBlockSignatureInvalid = MessageFormats::Hp + 13,
    VolumeBlockChecksumInvalid = MessageFormats::Hp + 14,
    SignaturePageSecondInvalid = MessageFormats::Hp + 15,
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
    HpHssKeysSignatureInvalid = MessageFormats::Controller + 23,
    HpHssCodeSignatureInvalid = MessageFormats::Controller + 24,
    HuaweiPackageChecksumInvalid = MessageFormats::Controller + 25,
    HuaweiPackageFirmwareChecksumInvalid = MessageFormats::Controller + 26,
    ThunderboltSignatureInvalid = MessageFormats::Controller + 27,
};
}

struct Message {
    UINT8 level;
    UINT32 number; // Says which place in the code added it
    UString text;
    UModelIndex index; // The item it is about, invalid for none
};

// A message about an item that isn't in the tree yet, with the part of the text behind the item's name
struct MessageText {
    UINT32 number;
    UString text;

    MessageText() : number(0) { }
    MessageText(const UINT32 messageNumber, const UString & messageText) : number(messageNumber), text(messageText)
    { }
};

// The level as the word in front of a message in text output
inline UString messageLevelToUString(const UINT8 level)
{
    switch (level) {
        case MessageLevels::Info:    return UString("info");
        case MessageLevels::Warning: return UString("warning");
        default:                     return UString("error");
    }
}

// The number as the output shows it: "VOL-004"
UString messageNumberToUString(const UINT32 number);

// A message as a line of text output: "error VOL-004 at 1A0000h: text". The place is the base of the item the
// message is about. An item in unpacked data has none, so there it is "inside" and the base of the packed item
UString messageToUString(const TreeModel* model, const Message & message);

// Real images have a few hundred messages at most, and a window has a line for each of them
#define MAX_MESSAGES 10000

// A class that keeps messages
class MessageSource {
public:
    std::vector<Message> getMessages() const { return messagesVector; }
    void clearMessages() { messagesVector.clear(); }

protected:
    void msgInfo(const UINT32 number, const UString & text, const UModelIndex & index = UModelIndex())
    {
        addNew(MessageLevels::Info, number, text, index);
    }
    void msgWarning(const UINT32 number, const UString & text, const UModelIndex & index = UModelIndex())
    {
        addNew(MessageLevels::Warning, number, text, index);
    }
    void msgError(const UINT32 number, const UString & text, const UModelIndex & index = UModelIndex())
    {
        addNew(MessageLevels::Error, number, text, index);
    }

    // The last message says that others are left out
    void addMessage(const Message & message);

    std::vector<Message> messagesVector;

private:
    void addNew(const UINT8 level, const UINT32 number, const UString & text, const UModelIndex & index)
    {
        const Message message = { level, number, text, index };
        addMessage(message);
    }
};

#endif // MESSAGES_H
