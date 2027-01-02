/* records.h

Copyright (c) 2015, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHWARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

Records keep the facts a parser finds about an item that the builder needs to write it again
(TreeModel::addRecord), so the builder doesn't parse the image a second way

*/

#ifndef RECORDS_H
#define RECORDS_H

#include "basetypes.h"

// The kind of each record. A fact learned after an item's record was added, such as the size a decompression
// needed, is a record of its own, as records are never changed
namespace RecordKinds {
enum : UINT16 {
    Volume = 1,
    VolumeCut = 2,
    VolumeUsedSpace = 3,
    VolumeCopy = 4,
    File = 10,
    CompressedSection = 20,
    CompressedSectionBody = 21,
    GuidedSection = 22,
    GuidedSectionBody = 23,
    FreeformGuidedSection = 24,
    PspDecompression = 25,
    TeImageSection = 30,
    TeImageBaseType = 31,
    Pe32ImageSection = 32,
    ImageRelocations = 33,
    NvarEntry = 40,
    AddressMapping = 50,
    SplitItem = 51,
    SplitItemRest = 52,
    PadFileGuid = 100,
    LastSectionPadding = 101,
    Integrity = 110,
    SignatureBlock = 111,
    StoredHash = 112,
    HashedRegion = 113,
    RootCertificate = 114,
    Reference = 120,
    Pin = 130,
    RecoveryPath = 140,
    CopiedRanges = 150,
    BootBlockCopy = 151,
    PackagePart = 152
};
}

// How a hash is calculated and stored
namespace StoredHashForms {
enum : UINT8 {
    Plain = 1,
    FlashDescriptor =
        2,           // Over dwords with their bytes reversed and the hash itself as FFh, stored last byte first
    CbfsHeaders = 3, // Over the headers of the files in a CBFS, which can be others after a change
    CbfsData = 4,    // Over the data of the file whose header has the hash, which can get another size
    ErasedGaps = 5   // Over the region in the item's record, with FFh in place of what the ranges leave out
};
}

// Why an item must stay at its address
namespace PinReasons {
enum : UINT8 {
    RunsInPlace = 1,
    RomHole = 2,
    FfsFixedAttribute = 3,
    LocatedByAddress = 4,
    NotUnderstood = 5,
    WrittenAtRunTime = 6 // A store that firmware writes to, and keeps its address or its erase blocks for that
};
}

// The detail of a NotUnderstood pin: what the parser couldn't account for, so the builder can't move the item
namespace NotUnderstoodCauses {
enum : UINT8 {
    AlignmentBytes = 1,
    DataPadding = 2,
    UnknownRegion = 3,
    RecordsDropped = 4,
    UnknownPointer = 5 // Firmware needs it before there is memory, and nothing the parser knows points at it
};
}

// What the firmware or the platform reads on its way to a working system, so a builder keeps it intact
namespace RecoveryPathReasons {
enum : UINT8 {
    Descriptor = 1,
    MeRegion = 2,
    ResetVectorVolume = 3,
    Fit = 4,
    Acm = 5,
    AmdEmbeddedFirmware = 6,
    AmdDirectory = 7,
    BootBlock = 8 // Of a coreboot image
};
}

// Whether an image can be moved: it holds base relocations, or none, or its linker stripped them and said so,
// which binds it to its image base even where a relocation directory is left
namespace ImageRelocations {
enum : UINT8 { None = 0, Present = 1, Stripped = 2 };
}

// The mechanism that protects the bytes of an integrity record: a format with hashes of ranges, or a signature
namespace IntegrityMechanisms {
enum : UINT8 {
    BootGuardIbb = 1,
    BootGuardPostIbb = 2,
    BootGuardObb = 3,
    KeyManifestSignature = 4,
    BootPolicySignature = 5,
    MicrosoftPmda = 6,
    AmiV1 = 7,
    AmiV2 = 8,
    AmiV3 = 9,
    Phoenix = 10,
    Insyde = 11,
    HpRanges = 12,
    DellRanges = 13,
    FspManifestSignature = 14,
    FspHash = 15,
    HpSignature = 16,
    PfrRanges = 17,
    ControllerRanges = 18,
    AcmSignature = 19,
    VolumeSignature = 20,
    FmpSignature = 21,
    MeManifestSignature = 22,
    AcmXmss = 23,
    MeManifestXmss = 24,
    AptioSignature = 25,
    AptioRootSignature = 26,
    MeModuleHash = 27,
    MePartitionHash = 28,
    HpTableSignature = 29,
    DellSignature = 30,
    ControllerHash = 31,
    ControllerSignature = 32,
    SlicSignature = 33,
    FasrSignature = 34,
    SectionSignature = 35,
    DescriptorHash = 36,
    PfrContentHash = 37,
    PfrSignature = 38,
    InsydeCapsuleHash = 39,
    CseBootPolicyHash = 40,
    PspSignature = 41,
    PspKeySignature = 42,
    PspBiosSignature = 43,
    CbfsFileHash = 44,
    DellVolumeHash = 45,
    BootGuardBsis = 46,
    HpHashTable = 47,
    AmiHashedRomLayout = 48,
    LenovoTcpaBlock = 49,
    LenovoObbDigest = 50,
    BiosGuardSignature = 51,
    HpHashTableSignature = 52,
    VbootSignature = 53,
    CbfsHeadersHash = 54,
    FlashMapHash = 55,
    QualcommSegmentHash = 56,
    QualcommSignature = 57,
    FasrVolumeHash = 58,
    InsydeSbbDigest = 59,
    LenovoTcpaSignature = 60,
    AmiPackageSignature = 61
};
}

// Whether a mechanism is a signature, which nobody can make again without its private key. The others are hashes
inline bool isSignatureMechanism(const UINT8 mechanism)
{
    switch (mechanism) {
        case IntegrityMechanisms::KeyManifestSignature:
        case IntegrityMechanisms::BootPolicySignature:
        case IntegrityMechanisms::FspManifestSignature:
        case IntegrityMechanisms::HpRanges:
        case IntegrityMechanisms::BiosGuardSignature:
        case IntegrityMechanisms::HpSignature:
        case IntegrityMechanisms::HpHashTableSignature:
        case IntegrityMechanisms::QualcommSignature:
        case IntegrityMechanisms::ControllerRanges:
        case IntegrityMechanisms::AcmSignature:
        case IntegrityMechanisms::VolumeSignature:
        case IntegrityMechanisms::FmpSignature:
        case IntegrityMechanisms::MeManifestSignature:
        case IntegrityMechanisms::AcmXmss:
        case IntegrityMechanisms::MeManifestXmss:
        case IntegrityMechanisms::AptioSignature:
        case IntegrityMechanisms::AptioRootSignature:
        case IntegrityMechanisms::HpTableSignature:
        case IntegrityMechanisms::DellSignature:
        case IntegrityMechanisms::ControllerSignature:
        case IntegrityMechanisms::SlicSignature:
        case IntegrityMechanisms::FasrSignature:
        case IntegrityMechanisms::SectionSignature:
        case IntegrityMechanisms::PfrSignature:
        case IntegrityMechanisms::PspSignature:
        case IntegrityMechanisms::PspKeySignature:
        case IntegrityMechanisms::PspBiosSignature:
        case IntegrityMechanisms::LenovoTcpaSignature:
        case IntegrityMechanisms::AmiPackageSignature:
        case IntegrityMechanisms::VbootSignature:       return true;
    }
    return false;
}

// What verifying found. NotVerified stands for an algorithm, key or scheme the parser can't verify. The builder
// asks about a change to what it covers, as it can't tell whether the platform accepts it
namespace IntegrityResults {
enum : UINT8 { Valid = 1, Invalid = 2, NotVerified = 3 };
}

// The result of a check that could be made
inline UINT8 integrityResultOf(const bool valid)
{
    return valid ? IntegrityResults::Valid : IntegrityResults::Invalid;
}

// How a reference field holds its target
namespace ReferenceEncodings {
enum : UINT8 {
    // A 32-bit address below 4 GB, in a field of 4 or 8 bytes
    PhysicalAddress = 1,
    // One the PSP reads the flash at, in the AMD ROM holding the item: the BIOS runs at other addresses than the
    // flash is read at there
    AmdPhysicalAddress = 2,
    // Counts as if the BIOS region with the source in it ended at 4 GB
    BiosRegionAddress = 3,
    // The distance of a 16-bit jump near the top of the address space, 1 or 2 bytes wide, counted from the byte
    // behind it
    RelativeJump = 4,
    // The number of a 4 KB page in the last megabyte below 4 GB
    StartupPage = 5,
    SwappedPhysicalAddress = 6, // For after a top swap, which exchanges the two boot blocks below 4 GB
    ListOffset = 7,             // From the start of the item around the source, which lists it
    ListEndOffset = 8,          // From its end
    FlashOffset = 9,            // From the start of the image with a flash descriptor around the source
    VolumeOffset = 10           // From the start of the volume around the source, also into the volumes behind it
};
}

// What a reference is for, when its item has several
namespace ReferencePurposes {
enum : UINT8 { Unnamed, ResetVector, FitPointer, PeiCoreEntryPoint, BootVolume, ApStartupCode, MasterHeader };
}

// Gaps between fields are explicit reserved fields, so a record has no indeterminate bytes,
// and the size checks at the end make sure that a new field can't bring padding back

// clang-format off
typedef struct VOLUME_RECORD_ {
    EFI_GUID extendedHeaderGuid;
    UINT32   alignment;
    UINT32   usedSpace;
    UINT8    ffsVersion;
    UINT8    emptyByte;
    UINT8    revision;
    BOOLEAN  hasExtendedHeader;
    BOOLEAN  hasAppleCrc32;
    BOOLEAN  isWeakAligned;
    UINT8    reserved[2];
    enum { kind = RecordKinds::Volume };
} VOLUME_RECORD;

typedef struct VOLUME_CUT_RECORD_ {
    UINT32   cutSize;  // bytes the volume is missing at its end, its header states them anyway: free space,
                       // or any data in a volume the brute-force search found cut short by the end of its leaf
    enum { kind = RecordKinds::VolumeCut };
} VOLUME_CUT_RECORD;

// Added when the used space the volume header states ends where its files do
typedef struct VOLUME_USED_SPACE_RECORD_ {
    UINT32   usedSpace;
    enum { kind = RecordKinds::VolumeUsedSpace };
} VOLUME_USED_SPACE_RECORD;

// One for each copy of a volume in the image: a change to one of them may have to be made to the others as well
typedef struct VOLUME_COPY_RECORD_ {
    UINT32   base;       // of the copy
    BOOLEAN  relocated;  // the copy differs by the distance between the two in its addresses
    UINT8    reserved[3];
    enum { kind = RecordKinds::VolumeCopy };
} VOLUME_COPY_RECORD;

typedef struct FILE_RECORD_ {
    UINT8    emptyByte;
    UINT8    reserved[3];
    EFI_GUID guid;
    enum { kind = RecordKinds::File };
} FILE_RECORD;

typedef struct GUIDED_SECTION_RECORD_ {
    EFI_GUID guid;
    enum { kind = RecordKinds::GuidedSection };
} GUIDED_SECTION_RECORD;

typedef struct GUIDED_SECTION_BODY_RECORD_ {
    UINT32   dictionarySize;
    enum { kind = RecordKinds::GuidedSectionBody };
} GUIDED_SECTION_BODY_RECORD;

typedef struct FREEFORM_GUIDED_SECTION_RECORD_ {
    EFI_GUID guid;
    enum { kind = RecordKinds::FreeformGuidedSection };
} FREEFORM_GUIDED_SECTION_RECORD;

typedef struct COMPRESSED_SECTION_RECORD_ {
    UINT32 uncompressedSize;
    UINT8  compressionType;
    UINT8  reserved[3];
    enum { kind = RecordKinds::CompressedSection };
} COMPRESSED_SECTION_RECORD;

typedef struct COMPRESSED_SECTION_BODY_RECORD_ {
    UINT32 dictionarySize;
    UINT8  algorithm;
    UINT8  reserved[3];
    enum { kind = RecordKinds::CompressedSectionBody };
} COMPRESSED_SECTION_BODY_RECORD;

// Added to the item where the data of a BIOS image the PSP decompresses begins, before the x86 side starts:
// the PSP puts it at the destination its BIOS directory entry names, so the items in it keep their addresses
typedef struct PSP_DECOMPRESSION_RECORD_ {
    UINT64 destination;
    enum { kind = RecordKinds::PspDecompression };
} PSP_DECOMPRESSION_RECORD;

typedef struct TE_IMAGE_SECTION_RECORD_ {
    UINT32 originalImageBase;
    UINT32 adjustedImageBase;
    enum { kind = RecordKinds::TeImageSection };
} TE_IMAGE_SECTION_RECORD;

typedef struct TE_IMAGE_BASE_TYPE_RECORD_ {
    UINT8  imageBaseType;
    UINT8  reserved[3];
    enum { kind = RecordKinds::TeImageBaseType };
} TE_IMAGE_BASE_TYPE_RECORD;

// The image base a PE32 or PE32+ image was linked at, which says whether it runs where it lies
typedef struct PE32_IMAGE_SECTION_RECORD_ {
    UINT64 imageBase;
    enum { kind = RecordKinds::Pe32ImageSection };
} PE32_IMAGE_SECTION_RECORD;

// Whether a PE32 or TE image can be rebased, one of ImageRelocations
typedef struct IMAGE_RELOCATIONS_RECORD_ {
    UINT8  relocations;
    UINT8  reserved[3];
    enum { kind = RecordKinds::ImageRelocations };
} IMAGE_RELOCATIONS_RECORD;

typedef struct NVAR_ENTRY_RECORD_ {
    UINT8   emptyByte;
    BOOLEAN isValid;
    UINT8   reserved[2];
    UINT32  next;
    enum { kind = RecordKinds::NvarEntry };
} NVAR_ENTRY_RECORD;

// Added to the item whose bytes the parser placed in the physical address space: an offset in the item's bytes
// plus addressDiff is the address the CPU reads them at, so references by address can be turned into items
typedef struct ADDRESS_MAPPING_RECORD_ {
    UINT64   addressDiff;
    enum { kind = RecordKinds::AddressMapping };
} ADDRESS_MAPPING_RECORD;

// Added to an item whose data goes on at another place of the image. The first firstSize bytes of the data are the
// item's body, the rest lies at restBase, and the item's children lie in the whole, kept as its uncompressed data
typedef struct SPLIT_ITEM_RECORD_ {
    UINT32   firstSize;
    UINT32   restBase;
    enum { kind = RecordKinds::SplitItem };
} SPLIT_ITEM_RECORD;

// Added to the item of the rest, with the base of the item that has the SPLIT_ITEM_RECORD
typedef struct SPLIT_ITEM_REST_RECORD_ {
    UINT32   itemBase;
    enum { kind = RecordKinds::SplitItemRest };
} SPLIT_ITEM_REST_RECORD;

// One for each GUID the pad files of a volume use, in the order each first appears: a pad file written anew
// must take the GUID its volume's pad files use, or some firmware refuses to boot
typedef struct PAD_FILE_GUID_RECORD_ {
    EFI_GUID guid;
    UINT32   count;
    enum { kind = RecordKinds::PadFileGuid };
} PAD_FILE_GUID_RECORD;

// Added to a file or an encapsulation section whose last section is followed by alignment bytes: encapsulated
// data often pads its last section that way, files seldom do, and both kinds share a volume
typedef struct LAST_SECTION_PADDING_RECORD_ {
    UINT32   alignment;
    enum { kind = RecordKinds::LastSectionPadding };
} LAST_SECTION_PADDING_RECORD;

// Added to the item whose bytes hold a hash or signature, once for each range of image bytes it covers: the
// range as an offset from the start of the image and a size (0 when no range is known), the TCG hash algorithm,
// the mechanism, the result, and a group number shared by the ranges that one hash covers
typedef struct INTEGRITY_RECORD_ {
    UINT32   offset;
    UINT32   size;
    UINT32   group;
    UINT16   algorithm;
    UINT8    mechanism;
    UINT8    result;
    enum { kind = RecordKinds::Integrity };
} INTEGRITY_RECORD;

// Added to an item that holds its own signature or hash, for the bytes these can't cover: those of the key and
// of the signature or hash itself, and the room for checking it that some formats have next to them. The offset
// counts from the start of the image, and the group is that of the integrity records of the signature or hash
typedef struct SIGNATURE_BLOCK_RECORD_ {
    UINT32   offset;
    UINT32   size;
    UINT32   group;
    enum { kind = RecordKinds::SignatureBlock };
} SIGNATURE_BLOCK_RECORD;

// Where a hash is stored, on the item whose own bytes hold it. What it covers is in the integrity records of the
// same group, in the order it goes over them. They can lie on another item, such as the table around an entry
typedef struct STORED_HASH_RECORD_ {
    UINT32   group;
    UINT32   offset;    // In the item's bytes (header, body and tail)
    UINT16   algorithm; // Which tells its size too
    UINT8    form;      // One of StoredHashForms
    UINT8    reserved;
    enum { kind = RecordKinds::StoredHash };
} STORED_HASH_RECORD;

// Added to an item with a hash of the form ErasedGaps: the bytes from the first to the last one it goes over. The
// offset counts from the start of the image. The integrity records have only the parts that aren't taken as FFh
typedef struct HASHED_REGION_RECORD_ {
    UINT32   offset;
    UINT32   size;
    enum { kind = RecordKinds::HashedRegion };
} HASHED_REGION_RECORD;

// Whose signature a root certificate stands behind
namespace CertificateSigners {
enum : UINT8 {
    Vendor = 1,
    Qualcomm = 2
};
}

// Added to an item with a signature for the last certificate of each signer. Nothing in the image vouches for it:
// a device compares its hash with the one in its fuses. A hash shorter than the field has zeros behind it
typedef struct ROOT_CERTIFICATE_RECORD_ {
    UINT16   algorithm;
    UINT8    signer; // One of CertificateSigners
    UINT8    reserved;
    UINT8    hash[SHA384_HASH_SIZE];
    enum { kind = RecordKinds::RootCertificate };
} ROOT_CERTIFICATE_RECORD;

// Added to what tells that firmware copies the boot block over its backup or back, as offsets in the image. The
// boot block is the second range. A script that does it is certain, data that such firmware uses are not
typedef struct COPIED_RANGES_RECORD_ {
    UINT32   first;
    UINT32   second;
    UINT32   size;
    BOOLEAN  certain;
    UINT8    reserved[3];
    enum { kind = RecordKinds::CopiedRanges };
} COPIED_RANGES_RECORD;

// Added to what tells that the next start of the firmware writes the boot block anew from a packed copy with a
// valid signature: where the boot block lies in the image
typedef struct BOOT_BLOCK_COPY_RECORD_ {
    UINT32   offset;
    UINT32   size;
    enum { kind = RecordKinds::BootBlockCopy };
} BOOT_BLOCK_COPY_RECORD;

// Added to a part of an update package: where its unpacked data go in the flash, or in the BIOS region if the
// package is for that alone
namespace PackagePartFlags {
enum : UINT32 {
    HasAddress = 0x1,
    IsBackup = 0x2, // A second copy, which an update doesn't write in any case
};
}
typedef struct PACKAGE_PART_RECORD_ {
    UINT32   address;
    UINT32   flags; // Some of PackagePartFlags
    enum { kind = RecordKinds::PackagePart };
} PACKAGE_PART_RECORD;

// A field of an item that points at other bytes, such as the address of a FIT entry: where the field lies in
// the item's bytes (header, body and tail) and how wide it is, its raw value and encoding, what it is for, and
// whether the parser found no item at the target. A builder that moves the target writes the field anew
typedef struct REFERENCE_RECORD_ {
    UINT64   value;
    UINT32   field;
    UINT8    width;
    UINT8    encoding;
    BOOLEAN  notFound;
    UINT8    purpose;
    UINT32   swapSize; // Of each block that a top swap exchanges, 0 for all other encodings
    // An item in a copy of a part of the image holds the addresses of the original. This is how far the copy
    // lies in front of the original, modulo 4 GB, if the address leads to an item of the copy, and 0 otherwise
    UINT32   copyDistance;
    enum { kind = RecordKinds::Reference };
} REFERENCE_RECORD;

// An item that must stay at its address, with a record for each reason that holds; the detail is 0 for reasons
// that have none. Only items with fixed addresses get pins: those in the image, and in data the PSP decompresses
// before the x86 side starts, not those in data decompressed later, which goes wherever memory is free
typedef struct PIN_RECORD_ {
    UINT8    reason;
    UINT8    detail;
    UINT8    reserved[2];
    enum { kind = RecordKinds::Pin };
} PIN_RECORD;

// An item on a recovery path, with a record for each reason that holds
typedef struct RECOVERY_PATH_RECORD_ {
    UINT8    reason;
    UINT8    reserved[3];
    enum { kind = RecordKinds::RecoveryPath };
} RECOVERY_PATH_RECORD;
// clang-format on

static_assert(sizeof(VOLUME_RECORD) == 32, "VOLUME_RECORD must not have padding");
static_assert(sizeof(VOLUME_CUT_RECORD) == 4, "VOLUME_CUT_RECORD must not have padding");
static_assert(sizeof(VOLUME_USED_SPACE_RECORD) == 4, "VOLUME_USED_SPACE_RECORD must not have padding");
static_assert(sizeof(VOLUME_COPY_RECORD) == 8, "VOLUME_COPY_RECORD must not have padding");
static_assert(sizeof(FILE_RECORD) == 20, "FILE_RECORD must not have padding");
static_assert(sizeof(GUIDED_SECTION_RECORD) == 16, "GUIDED_SECTION_RECORD must not have padding");
static_assert(sizeof(GUIDED_SECTION_BODY_RECORD) == 4, "GUIDED_SECTION_BODY_RECORD must not have padding");
static_assert(sizeof(FREEFORM_GUIDED_SECTION_RECORD) == 16,
              "FREEFORM_GUIDED_SECTION_RECORD must not have padding");
static_assert(sizeof(COMPRESSED_SECTION_RECORD) == 8, "COMPRESSED_SECTION_RECORD must not have padding");
static_assert(sizeof(COMPRESSED_SECTION_BODY_RECORD) == 8, "COMPRESSED_SECTION_BODY_RECORD must not have padding");
static_assert(sizeof(PSP_DECOMPRESSION_RECORD) == 8, "PSP_DECOMPRESSION_RECORD must not have padding");
static_assert(sizeof(TE_IMAGE_SECTION_RECORD) == 8, "TE_IMAGE_SECTION_RECORD must not have padding");
static_assert(sizeof(TE_IMAGE_BASE_TYPE_RECORD) == 4, "TE_IMAGE_BASE_TYPE_RECORD must not have padding");
static_assert(sizeof(PE32_IMAGE_SECTION_RECORD) == 8, "PE32_IMAGE_SECTION_RECORD must not have padding");
static_assert(sizeof(IMAGE_RELOCATIONS_RECORD) == 4, "IMAGE_RELOCATIONS_RECORD must not have padding");
static_assert(sizeof(NVAR_ENTRY_RECORD) == 8, "NVAR_ENTRY_RECORD must not have padding");
static_assert(sizeof(ADDRESS_MAPPING_RECORD) == 8, "ADDRESS_MAPPING_RECORD must not have padding");
static_assert(sizeof(SPLIT_ITEM_RECORD) == 8, "SPLIT_ITEM_RECORD must not have padding");
static_assert(sizeof(SPLIT_ITEM_REST_RECORD) == 4, "SPLIT_ITEM_REST_RECORD must not have padding");
static_assert(sizeof(PAD_FILE_GUID_RECORD) == 20, "PAD_FILE_GUID_RECORD must not have padding");
static_assert(sizeof(LAST_SECTION_PADDING_RECORD) == 4, "LAST_SECTION_PADDING_RECORD must not have padding");
static_assert(sizeof(INTEGRITY_RECORD) == 16, "INTEGRITY_RECORD must not have padding");
static_assert(sizeof(SIGNATURE_BLOCK_RECORD) == 4 + 4 + 4, "SIGNATURE_BLOCK_RECORD must not have padding");
static_assert(sizeof(STORED_HASH_RECORD) == 4 + 4 + 4, "STORED_HASH_RECORD must not have padding");
static_assert(sizeof(HASHED_REGION_RECORD) == 4 + 4, "HASHED_REGION_RECORD must not have padding");
static_assert(sizeof(ROOT_CERTIFICATE_RECORD) == 4 + SHA384_HASH_SIZE,
              "ROOT_CERTIFICATE_RECORD must not have padding");
static_assert(sizeof(COPIED_RANGES_RECORD) == 4 * 4, "COPIED_RANGES_RECORD must not have padding");
static_assert(sizeof(BOOT_BLOCK_COPY_RECORD) == 4 + 4, "BOOT_BLOCK_COPY_RECORD must not have padding");
static_assert(sizeof(PACKAGE_PART_RECORD) == 4 + 4, "PACKAGE_PART_RECORD must not have padding");
static_assert(sizeof(REFERENCE_RECORD) == 24, "REFERENCE_RECORD must not have padding");
static_assert(sizeof(PIN_RECORD) == 4, "PIN_RECORD must not have padding");
static_assert(sizeof(RECOVERY_PATH_RECORD) == 4, "RECOVERY_PATH_RECORD must not have padding");

#endif // RECORDS_H
