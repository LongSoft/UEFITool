/* types.h

Copyright (c) 2016, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#ifndef TYPES_H
#define TYPES_H

#include "basetypes.h"
#include "ustring.h"

// Actions
namespace Actions {
enum ActionTypes {
    NoAction = 50,
    Remove,
};
}

// Types. The size of their number makes the compiler refuse one too many
namespace Types {
enum ItemTypes : UINT8 {
    Root = 1, // An index without an item has the type 0
    Capsule,
    Image,
    Region,
    Padding,
    Volume,
    File,
    Section,
    FreeSpace,
    VssStore,
    Vss2Store,
    FtwStore,
    FdcStore,
    SysFStore,
    EvsaStore,
    PhoenixFlashMapStore,
    InsydeFlashDeviceMapStore,
    DellDvarStore,
    CmdbStore,
    NvarGuidStore,
    NvarEntry,
    VssEntry,
    SysFEntry,
    EvsaEntry,
    PhoenixFlashMapEntry,
    InsydeFlashDeviceMapEntry,
    DellDvarEntry,
    IntelMicrocode,
    SlicData,
    IfwiHeader,
    IfwiPartition,
    FptStore,
    FptEntry,
    FptPartition,
    BpdtStore,
    BpdtEntry,
    BpdtPartition,
    CpdStore,
    CpdEntry,
    CpdPartition,
    CpdExtension,
    CpdExtensionEntry,
    StartupApDataEntry,
    DirectoryTable,
    DirectoryTableEntry,
    AmdMicrocode,
    DirectoryRegion,
    PspFile,
    AcpiTable,
    // The 4 KB parts of the 16 KB descriptor region of Meteor Lake and later
    FlashDescriptor,
    // A PE or TE image outside of an image section
    ExecutableImage,
    // A code partition no partition table describes: one of an ME 6 or 7 update image, or a file holding one
    MePartition,
    IntelAcm,
    BootGuardKeyManifest,
    // Firmware of a controller whose kind nothing tells, see the types of the known kinds below
    ControllerFirmware,
    // A signed block of Intel's platform firmware resilience
    PfrBlock,
    // A legacy option ROM of a PCI device, such as a video BIOS
    OptionRom,
    // The settings of the board's displays for Intel's video BIOS and graphics drivers
    VideoBiosTable,
    // A picture, such as a logo shown at boot
    Picture,
    // An element of a Boot Guard boot policy, the last of which is its key signature
    BootPolicyElement,
    // A part of an ME 6 to 10 or TXE 1 and 2 code partition, whose manifest lists the modules without a CPD
    MeModule,
    MeManifestEntry,
    // An entry of the manifest in a PFR block
    PfrBlockEntry,
    // What an embedded controller has next to its firmware: a directory of it, and a manifest with lists of the
    // flash ranges to verify. The version of the BIOS for it has a page of its own
    ControllerDirectory,
    ControllerDirectoryEntry,
    ControllerManifest,
    ControllerRangeList,
    ControllerBiosVersion,
    // A list of the parts of the flash for the BIOS itself, and one of those parts
    BiosInfoTable,
    BiosInfoEntry,
    // Firmware of the controllers on the board, which vendors keep next to the BIOS
    EmbeddedControllerFirmware,
    SuperIoFirmware,
    KeyboardControllerFirmware,
    UsbControllerFirmware,
    UsbcControllerFirmware,
    ChipsetFirmware,
    // AMI's table of the areas of the image, and an area in it
    AmiRomLayout,
    AmiRomLayoutEntry,
    // Signatures and a checksum that HP adds to the firmware of Insyde
    HpVolumeBlock,
    // The files Insyde stores outside of volumes, and its tables of software and versions
    InsydeStoredFile,
    InsydeSoftwareList,
    InsydeVersionTable,
    // Insyde's changes to the SMBIOS tables, and one of them
    InsydeDmiStore,
    InsydeDmiEntry,
    // Tables of older Phoenix firmware: of the flash's ranges, of variables, and of named blocks of data
    PhoenixFlashDirectory,
    PhoenixFlashDirectoryEntry,
    PhoenixVariableStore,
    PhoenixVariableEntry,
    PhoenixBlockDirectory,
    // An EDK2 store of default settings, and those for a SKU and a set of defaults
    NsdbStore,
    NsdbEntry,
    // Intel's manifest with the hashes of the firmware support package
    FspManifest,
    // ASUS's copy of the board's data, such as its serial number
    AsusBackupStore,
    // Dell's table of flash ranges with their hashes, one of them, and the error correcting codes behind it
    DellHashTable,
    DellHashTableEntry,
    DellEccTable,
    // Two more blocks of Dell
    DellRecordTable,
    DellSistBlock,
    // A compressed block of Fujitsu
    FujitsuPackedData,
    // HP's copy of the boot block, or only the signature of one
    HpBootBlock,
    // HP's signatures, tables and logs
    HpSignaturePage,
    HpCopyTable,
    HpFlashLog,
    HpVersionBlock,
    HpRangeTable,
    HpRangeTableEntry,
    HpRomLayout,
    HpRomLayoutEntry,
    // A copy of a Lenovo LENV store, and a record of it
    LenvStore,
    LenvEntry,
    // Lenovo's list of flash ranges, its table of areas with their blocks of data, and its product data
    LenovoFlashMap,
    LenovoFlashMapEntry,
    LenovoAreaTable,
    LenovoAreaTableEntry,
    LenovoArea,
    LenovoVpd,
    // A picture in a format of Sony
    SonyPicture,
    // The table at the end of the microcode file of AMI
    AmiMicrocodeTable,
    BootGuardBootPolicy,
    // Intel's firmware interface table, and an entry of it
    IntelFit,
    IntelFitEntry,
    // What some entries of the FIT lead to, besides the parts of Boot Guard
    PlatformBootPolicy,
    FasrManifest,
    // A database of platform settings
    PcdDatabase,
    // The header of a component of Intel's firmware support package
    FspInfoHeader,

    // What an update of the firmware is matched against
    ImageDescriptor,

    // The update in a capsule for UEFI's firmware management protocol
    FmpPayload,

    // Where the settings are that Phoenix firmware keeps in the CMOS memory
    PhoenixCmosMap,
    PhoenixCmosVariable,

    // Which firmware of AMI an image holds, and when it was built
    AmiFirmwareId,

    // The text by which Intel's platform code names a BIOS: its board, version and build time
    BiosId,

    // Default settings for one or more boards, in the form with a section for each
    DefaultSettings,

    // The flash regions in an update capsule for Surface devices
    SurfaceRegionList,
    SurfaceRegionListEntry,
    // Firmware of the power unit of a processor, which the BIOS loads into it
    PowerUnitFirmware,
    // The $IMD image directory of server flash without a PCH, and a record of it
    ImdDirectory,
    ImdRecord,
    // The packed Windows agent of Absolute's anti-theft service
    AbsoluteAgent,
    // A table of SMBIOS structures, and a structure of it
    SmbiosTable,
    SmbiosStructure,
    // AMI's store of SMBIOS fields changed for one machine, and a record of it
    AmiDmiStore,
    AmiDmiEntry,
    // Wi-Fi firmware that Dell keeps packed with XZ
    DellWlanFirmware,
    // The copy of the Aptio capsule header in AMI's firmware
    AptioCapsuleHeader,
    // The settings of a component of Intel's firmware support package, which the boot loader can change
    FspSettings,
    // Intel's monitor in SMM that reports which resources SMM code can reach, and the manifest with its hashes
    PpamModule,
    PpamManifest,
    // The messages AMI's setup shows at start
    AmiSignOn,
    // A firmware component of the machine in Dell's list of them
    DellComponent,
    // The headers that firmware writes to the flash to make an empty NVRAM volume
    VolumeTemplate,
    // The map of the areas of the flash that coreboot and some controller firmware use, and an area of it
    CorebootFlashMap,
    CorebootFlashMapArea,
    // The file system of coreboot images, a file of it, and a segment of a payload file
    CbfsFileSystem,
    CbfsFile,
    CbfsPayloadSegment,
    // An archive in which coreboot images keep pictures, and a file of it
    CorebootArchive,
    CorebootArchiveFile,
    // A sound, such as the one a board plays at startup
    Sound,
    // The table with the hashes of the volumes in Dell images, and those of one volume
    DellVolumeHashTable,
    DellVolumeHashTableEntry,
    // The table with the hashes of the flash in HP images, and one range of it
    HpHashTable,
    HpHashTableEntry,
    // The areas of an image with the hash of each, which newer AMI firmware signs, and one of the areas
    AmiHashedRomLayout,
    AmiHashedRomLayoutEntry,
    // A block of ThinkPads with hashes of parts of the image, and one of its records
    LenovoTcpaBlock,
    LenovoTcpaRecord,
    BiosGuardScript,
    HpHashTableSignature,
    CseFileSystem,
    CseFile,
    // The key block of verified boot, with the preamble that signs the files of an area
    VbootBlock,
    // The block with its root key
    VbootGbb,
    // An ELF file of Qualcomm's boot loaders, its own headers, and its segments, one of which has their hashes
    QualcommImage,
    ElfHeaders,
    ElfSegment,
    QualcommHashSegment,
    // The version of a CSE partition, in a block in front of its manifest
    CpdVersion,
    // What Secure Boot trusts, and certificates
    SecureBootKeys,
    SignatureList,
    Certificate,
    PublicKey,
    // What AMD's firmware is configured with
    ApcbBlock,
    ApcbGroup,
    ApcbEntry,
    FujitsuFlashMap,
    FujitsuFlashMapEntry,
    LenovoTpmFirmware,
    // A page around a store of Qualcomm's UEFI variables, the store, and its groups and variables
    DstrPage,
    Var2Store,
    Var2Entry,
    // Pictures one behind the other in a section, which setup shows
    PictureList,
    HpVolumeSignature,
    // ASUS's log of the machine's data, and one version of a piece of it
    GpnvStore,
    GpnvBlock,
    HpBootCopyMark,
    // The settings from which the build of AMI firmware makes the manifests of Boot Guard
    AmiBootGuardSettings,
    ThunderboltFirmware,
    // An update that BIOS Guard writes, and a part of it, whose blocks join to a piece of the flash
    AmiBiosGuardPackage,
    AmiBiosGuardPackagePart,
};
}

namespace Subtypes {
enum ImageSubtypes {
    IntelImage = 90,
    UefiImage,
    AmdImage,
    MeUpdateImage,
};

enum CapsuleSubtypes {
    AptioSignedCapsule = 100,
    AptioUnsignedCapsule,
    UefiCapsule,
    ToshibaCapsule,
};

enum VolumeSubtypes {
    UnknownVolume = 110,
    Ffs2Volume,
    Ffs3Volume,
    NvramVolume,
    AppleMicrocodeVolume,
    PhoenixVolume,
};

enum RegionSubtypes {
    // Intel
    DescriptorRegion = 0,
    BiosRegion,
    MeRegion,
    GbeRegion,
    PdrRegion,
    DevExp1Region,
    Bios2Region,
    MicrocodeRegion,
    EcRegion,
    DevExp2Region,
    IeRegion,
    Tgbe1Region,
    Tgbe2Region,
    Reserved1Region,
    Reserved2Region,
    PttRegion,
    // Region 10 when it holds the OSSE, also known as IPSE, instead of the Innovation Engine, so it has no
    // region number of its own
    OsseRegion,
    // Regions 9 and 10 in the 16 KB descriptor layout of Meteor Lake and later are padding and ESE recovery
    // boot instead of DevExp2 and IE
    PaddingRegion,
    EseRegion,
    // Region 2 when it holds an $IMD image directory instead of ME firmware, on server flash without a PCH
    ImdRegion,
};

// AMD directory regions, after room for more Intel descriptor regions
enum DirectoryRegionSubtypes {
    PspL1DirectoryRegion = 80,
    PspL2DirectoryRegion,
    BiosL1DirectoryRegion,
    BiosL2DirectoryRegion,
};

enum DirectoryTableSubtypes {
    FirmwareEntryTable = 85,
};

enum PaddingSubtypes {
    ZeroPadding = 120,
    OnePadding,
    DataPadding,
};

enum NvarEntrySubtypes {
    InvalidNvarEntry = 130,
    InvalidLinkNvarEntry,
    LinkNvarEntry,
    DataNvarEntry,
    FullNvarEntry,
};

enum VssEntrySubtypes {
    InvalidVssEntry = 140,
    StandardVssEntry,
    AppleVssEntry,
    AuthVssEntry,
    IntelVssEntry,
};

enum Var2EntrySubtypes {
    GroupVar2Entry = 145,
    VariableVar2Entry,
};

enum SysFEntrySubtypes {
    InvalidSysFEntry = 150,
    NormalSysFEntry,
};

// Besides the directory that lists the file
enum PspFileSubtypes {
    UnlistedPspFile = 152,
};

enum DirectorySubtypes {
    PSPDirectory = 155,
    ComboDirectory,
    BIOSDirectory,
    ISHDirectory,
    AnyDirectory,
};

enum EvsaEntrySubtypes {
    InvalidEvsaEntry = 160,
    UnknownEvsaEntry,
    GuidEvsaEntry,
    NameEvsaEntry,
    DataEvsaEntry,
};

enum FlashMapEntrySubtypes {
    VolumeFlashMapEntry = 170,
    DataFlashMapEntry,
    UnknownFlashMapEntry,
};

enum DvarEntrySubtypes {
    InvalidDvarEntry = 180,
    NamespaceGuidDvarEntry,
    NameIdDvarEntry,
    UnknownDvarEntry,
    NameStringDvarEntry,
};

enum HpBootBlockSubtypes {
    BackupHpBootBlock = 38,
    SignatureHpBootBlock,
};

enum PictureSubtypes {
    GifPicture = 192,
    PcxPicture,
    TgaPicture,
    WebpPicture,
    JpegPicture = 197,
    BmpPicture,
    PngPicture,
};

enum SlicDataSubtypes {
    PubkeySlicData = 200,
    MarkerSlicData,
};

enum AcpiTableSubtypes {
    AmlAcpiTable = 70,
    DataAcpiTable,
    FacsAcpiTable,
};

// Intel ME-specific
enum IfwiPartitionSubtypes {
    DataIfwiPartition = 210,
    BootIfwiPartition,
};

// Of IFWI 1.7. The header of IFWI 1.6 has no copy
enum IfwiHeaderSubtypes {
    PrimaryIfwiHeader = 226,
    BackupIfwiHeader,
};

enum AmiBootGuardSettingsSubtypes {
    PrimaryAmiBootGuardSettings = 207,
    BackupAmiBootGuardSettings,
};

enum FptEntrySubtypes {
    ValidFptEntry = 220,
    InvalidFptEntry,
};

enum FptStoreSubtypes {
    PrimaryFptStore = 224,
    BackupFptStore,
};

enum FptPartitionSubtypes {
    CodeFptPartition = 230,
    DataFptPartition,
    GlutFptPartition,
    NvramFptPartition,
    GenericFptPartition,
    EffsFptPartition,
    UnknownFptPartition,
    ZeroFptPartition,
    OneFptPartition,
};

enum CpdPartitionSubtypes {
    ManifestCpdPartition = 240,
    MetadataCpdPartition,
    KeyCpdPartition,
    CodeCpdPartition,
};

enum PfrBlockSubtypes {
    UnknownPfrBlock = 244,
    PlatformManifestPfrBlock,
    VolumeManifestPfrBlock,
    UpdateCapsulePfrBlock,
    AttestationManifestPfrBlock,
    ControllerCapsulePfrBlock,
    BmcManifestPfrBlock,
    BmcCapsulePfrBlock,
};

enum PfrBlockEntrySubtypes {
    DefinitionPfrBlockEntry = 249,
    MeasurementPfrBlockEntry,
    UpdatePagesPfrBlockEntry,
};

// Whose controller a directory, a manifest, a part of them or a BIOS version is for
enum ControllerTableSubtypes {
    MicrochipControllerTable = 251,
};

enum MeModuleSubtypes {
    ManifestMeModule = 34,
    ChunkTableMeModule,
    HuffmanDataMeModule,
    CodeMeModule,
};

enum MeManifestEntrySubtypes {
    ModuleMeManifestEntry = 48,
    ExtensionMeManifestEntry,
};

enum IntelAcmSubtypes {
    TxtAcm = 50,
    StartupAcm,
    BootGuardAcm,
};

// The vendor of the controller or of its firmware. The last five are for firmware of unknown vendors, and for the
// pieces that some vendors keep next to the firmware
enum ControllerFirmwareSubtypes {
    SmscControllerFirmware = 20,
    MicrochipControllerFirmware,
    IteControllerFirmware,
    EneControllerFirmware,
    NuvotonControllerFirmware,
    AmdControllerFirmware,
    HuaweiControllerFirmware,
    HpControllerFirmware,
    InsydeControllerFirmware,
    AsusControllerFirmware,
    CypressControllerFirmware,
    InfineonControllerFirmware,
    TiControllerFirmware,
    ParadeControllerFirmware,
    IntelControllerFirmware,
    UnknownControllerFirmware = 202,
    ControllerFirmwareLoader,
    ControllerFirmwareParts,
    ControllerFirmwarePart,
    ControllerFirmwarePage,
};

enum StartupApDataEntrySubtypes {
    x86128kStartupApDataEntry = 250,
};

enum FlashDescriptorSubtypes {
    MainFlashDescriptor = 45,
    BackupFlashDescriptor,
    SpareFlashDescriptor,
};

// What a segment of a payload in a coreboot file system holds
enum CbfsPayloadSegmentSubtypes {
    UnknownCbfsPayloadSegment = 42,
    CodeCbfsPayloadSegment,
    DataCbfsPayloadSegment,
};

enum ExecutableImageSubtypes {
    Pe32ExecutableImage = 40,
    TeExecutableImage,
};

// The initial boot block (IBB) is what the startup ACM verifies, the post-IBB what the IBB verifies
enum BiosInfoEntrySubtypes {
    UnknownBiosInfoEntry = 53,
    IbbBiosInfoEntry = 212,
    PostIbbBiosInfoEntry,
    NotInFitBiosInfoEntry,
    MicrocodeBiosInfoEntry,
    AcmBiosInfoEntry,
    ManifestBiosInfoEntry,
    PolicyBiosInfoEntry,
    UnusedBiosInfoEntry,
};

// The components of an FSP set up temporary memory, memory and silicon, and O is the board manufacturer's part
enum FspInfoHeaderSubtypes {
    UnknownFspInfoHeader = 59,
    WholeFspInfoHeader,
    FspTInfoHeader,
    FspMInfoHeader,
    FspSInfoHeader,
    FspOInfoHeader,
};

// The component the settings are of, by the last letter of their signature
enum FspSettingsSubtypes {
    FspTSettings = 73,
    FspMSettings,
    FspSSettings,
};

// Whether the manifest is inside a PKCS#7 signature, or stands on its own
enum PpamManifestSubtypes {
    SignedPpamManifest = 76,
    UnsignedPpamManifest,
};

enum AmiRomLayoutEntrySubtypes {
    UnknownAmiRomArea = 65,
    VolumeAmiRomArea,
    DataAmiRomArea,
};

// By the size of a record's header. A store without records has none, as nothing tells its layout
enum AmiDmiStoreSubtypes {
    FourByteRecordsAmiDmiStore = 54,
    SixByteRecordsAmiDmiStore,
    SevenByteRecordsAmiDmiStore,
    NineByteRecordsAmiDmiStore,
};
}

// How much of an item's bytes the hashes and signatures of the image cover
namespace ItemCoverage {
enum : UINT8 { None = 0, Partial = 1, Full = 2 };
}

// What the covered bytes of an item are covered by. A hash can be made again after a change, a signature can't
// without its private key, and neither can a hash that lies in signed bytes
namespace CoverageKinds {
enum : UINT8 { Hash = 1, Signature = 2 };
}

// *ToUString conversion routines
extern UString actionTypeToUString(const UINT8 action);
extern UString itemTypeToUString(const UINT8 type);
extern UString itemSubtypeToUString(const UINT8 type, const UINT8 subtype);
// The extension of a file with the body of such an item, for the kinds that every system has programs for. Nothing
// for all others. The system runs or shows a file by its extension, so none of these may be that of a program
extern UString itemFileExtension(const UINT8 type, const UINT8 subtype);
extern UString compressionTypeToUString(const UINT8 algorithm);
extern UString regionTypeToUString(const UINT8 type);
// What hashes and signatures cover of an item and the worst of their results, nothing for an item without any
extern UString coverageToUString(const UINT8 coverage, const UINT8 result, const UINT8 kind);
extern UString hashTypeToUString(const UINT16 hash_agorithm_id);
extern UString tcgAlgorithmToUString(const UINT16 algorithm_id);
extern UString integrityMechanismToUString(const UINT8 mechanism);
extern UString integrityResultToUString(const UINT8 result);

#endif // TYPES_H
