/* names.cpp

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#include "names.h"

#include <cstddef>
#include <cstring>

#include "../formats/coreboot/coreboot_cbfs.h"
#include "../formats/uefi/uefi_file.h"
#include "../formats/uefi/uefi_section.h"
#include "../types.h"

// A new type or subtype needs its name here and in utef.schema.json. A name never changes, as programs know it

struct SubtypeName {
    UINT8 subtype;
    const char* name;
};

struct TypeName {
    UINT8 type;
    const char* name;
    const SubtypeName* subtypes; // NULL if the type has none
    size_t numSubtypes;
};

template <size_t Count> static constexpr size_t countOf(const SubtypeName (&)[Count])
{
    return Count;
}

static const SubtypeName capsuleNames[] = {
    { Subtypes::AptioSignedCapsule, "aptio-signed" },
    { Subtypes::AptioUnsignedCapsule, "aptio-unsigned" },
    { Subtypes::UefiCapsule, "uefi" },
    { Subtypes::ToshibaCapsule, "toshiba" },
};

static const SubtypeName imageNames[] = {
    { Subtypes::IntelImage, "intel" },
    { Subtypes::UefiImage, "uefi" },
    { Subtypes::AmdImage, "amd" },
    { Subtypes::MeUpdateImage, "me-update" },
};

static const SubtypeName regionNames[] = {
    { Subtypes::DescriptorRegion, "descriptor" },
    { Subtypes::BiosRegion, "bios" },
    { Subtypes::MeRegion, "me" },
    { Subtypes::GbeRegion, "gbe" },
    { Subtypes::PdrRegion, "pdr" },
    { Subtypes::DevExp1Region, "dev-exp1" },
    { Subtypes::Bios2Region, "bios2" },
    { Subtypes::MicrocodeRegion, "microcode" },
    { Subtypes::EcRegion, "ec" },
    { Subtypes::DevExp2Region, "dev-exp2" },
    { Subtypes::IeRegion, "ie" },
    { Subtypes::Tgbe1Region, "tgbe1" },
    { Subtypes::Tgbe2Region, "tgbe2" },
    { Subtypes::Reserved1Region, "reserved1" },
    { Subtypes::Reserved2Region, "reserved2" },
    { Subtypes::PttRegion, "ptt" },
    { Subtypes::OsseRegion, "osse" },
    { Subtypes::PaddingRegion, "padding" },
    { Subtypes::EseRegion, "ese" },
    { Subtypes::ImdRegion, "imd" },
    { Subtypes::PspL1DirectoryRegion, "psp-l1" },
    { Subtypes::PspL2DirectoryRegion, "psp-l2" },
    { Subtypes::BiosL1DirectoryRegion, "bios-l1" },
    { Subtypes::BiosL2DirectoryRegion, "bios-l2" },
};

static const SubtypeName paddingNames[] = {
    { Subtypes::ZeroPadding, "zero" },
    { Subtypes::OnePadding, "one" },
    { Subtypes::DataPadding, "data" },
};

static const SubtypeName volumeNames[] = {
    { Subtypes::UnknownVolume, "unknown" },
    { Subtypes::Ffs2Volume, "ffs2" },
    { Subtypes::Ffs3Volume, "ffs3" },
    { Subtypes::NvramVolume, "nvram" },
    { Subtypes::AppleMicrocodeVolume, "apple-microcode" },
    { Subtypes::PhoenixVolume, "phoenix" },
};

static const SubtypeName fileNames[] = {
    { EFI_FV_FILETYPE_RAW, "raw" },
    { EFI_FV_FILETYPE_FREEFORM, "freeform" },
    { EFI_FV_FILETYPE_SECURITY_CORE, "sec-core" },
    { EFI_FV_FILETYPE_PEI_CORE, "pei-core" },
    { EFI_FV_FILETYPE_DXE_CORE, "dxe-core" },
    { EFI_FV_FILETYPE_PEIM, "pei-module" },
    { EFI_FV_FILETYPE_DRIVER, "dxe-driver" },
    { EFI_FV_FILETYPE_COMBINED_PEIM_DRIVER, "combined-pei-dxe" },
    { EFI_FV_FILETYPE_APPLICATION, "application" },
    { EFI_FV_FILETYPE_MM, "smm-module" },
    { EFI_FV_FILETYPE_FIRMWARE_VOLUME_IMAGE, "volume-image" },
    { EFI_FV_FILETYPE_COMBINED_MM_DXE, "combined-smm-dxe" },
    { EFI_FV_FILETYPE_MM_CORE, "smm-core" },
    { EFI_FV_FILETYPE_MM_STANDALONE, "mm-standalone-module" },
    { EFI_FV_FILETYPE_MM_CORE_STANDALONE, "mm-standalone-core" },
    { PHOENIX_FILETYPE_FLASH_CODE, "phoenix-flash-code" },
    { EFI_FV_FILETYPE_PAD, "pad" },
};

static const SubtypeName sectionNames[] = {
    { EFI_SECTION_COMPRESSION, "compressed" },
    { EFI_SECTION_GUID_DEFINED, "guid-defined" },
    { EFI_SECTION_DISPOSABLE, "disposable" },
    { EFI_SECTION_PE32, "pe32" },
    { EFI_SECTION_PIC, "pic" },
    { EFI_SECTION_TE, "te" },
    { EFI_SECTION_DXE_DEPEX, "dxe-depex" },
    { EFI_SECTION_VERSION, "version" },
    { EFI_SECTION_USER_INTERFACE, "ui" },
    { EFI_SECTION_COMPATIBILITY16, "16-bit" },
    { EFI_SECTION_FIRMWARE_VOLUME_IMAGE, "volume-image" },
    { EFI_SECTION_FREEFORM_SUBTYPE_GUID, "freeform-guid" },
    { EFI_SECTION_RAW, "raw" },
    { EFI_SECTION_PEI_DEPEX, "pei-depex" },
    { EFI_SECTION_MM_DEPEX, "mm-depex" },
    { INSYDE_SECTION_POSTCODE, "insyde-postcode" },
    { PHOENIX_SECTION_POSTCODE, "phoenix-postcode" },
    { PHOENIX_SECTION_PE32, "phoenix-pe32" },
    { PHOENIX_SECTION_CODE_REFERENCE, "phoenix-code-reference" },
};

static const SubtypeName nvarEntryNames[] = {
    { Subtypes::InvalidNvarEntry, "invalid" }, { Subtypes::InvalidLinkNvarEntry, "invalid-link" },
    { Subtypes::LinkNvarEntry, "link" },       { Subtypes::DataNvarEntry, "data" },
    { Subtypes::FullNvarEntry, "full" },
};

static const SubtypeName vssEntryNames[] = {
    { Subtypes::InvalidVssEntry, "invalid" }, { Subtypes::StandardVssEntry, "standard" },
    { Subtypes::AppleVssEntry, "apple" },     { Subtypes::AuthVssEntry, "auth" },
    { Subtypes::IntelVssEntry, "intel" },
};

static const SubtypeName sysFEntryNames[] = {
    { Subtypes::InvalidSysFEntry, "invalid" },
    { Subtypes::NormalSysFEntry, "normal" },
};

static const SubtypeName evsaEntryNames[] = {
    { Subtypes::InvalidEvsaEntry, "invalid" }, { Subtypes::UnknownEvsaEntry, "unknown" },
    { Subtypes::GuidEvsaEntry, "guid" },       { Subtypes::NameEvsaEntry, "name" },
    { Subtypes::DataEvsaEntry, "data" },
};

static const SubtypeName phoenixFlashMapEntryNames[] = {
    { Subtypes::VolumeFlashMapEntry, "volume" },
    { Subtypes::DataFlashMapEntry, "data" },
    { Subtypes::UnknownFlashMapEntry, "unknown" },
};

static const SubtypeName dellDvarEntryNames[] = {
    { Subtypes::InvalidDvarEntry, "invalid" }, { Subtypes::NamespaceGuidDvarEntry, "namespace-guid" },
    { Subtypes::NameIdDvarEntry, "name-id" },  { Subtypes::NameStringDvarEntry, "name-string" },
    { Subtypes::UnknownDvarEntry, "unknown" },
};

static const SubtypeName slicDataNames[] = {
    { Subtypes::PubkeySlicData, "pubkey" },
    { Subtypes::MarkerSlicData, "marker" },
};

static const SubtypeName ifwiHeaderNames[] = {
    { Subtypes::PrimaryIfwiHeader, "primary" },
    { Subtypes::BackupIfwiHeader, "backup" },
};

static const SubtypeName ifwiPartitionNames[] = {
    { Subtypes::BootIfwiPartition, "boot" },
    { Subtypes::DataIfwiPartition, "data" },
};

static const SubtypeName fptStoreNames[] = {
    { Subtypes::PrimaryFptStore, "primary" },
    { Subtypes::BackupFptStore, "backup" },
};

static const SubtypeName fptEntryNames[] = {
    { Subtypes::ValidFptEntry, "valid" },
    { Subtypes::InvalidFptEntry, "invalid" },
};

static const SubtypeName fptPartitionNames[] = {
    { Subtypes::CodeFptPartition, "code" },       { Subtypes::DataFptPartition, "data" },
    { Subtypes::GlutFptPartition, "glut" },       { Subtypes::NvramFptPartition, "nvram" },
    { Subtypes::GenericFptPartition, "generic" }, { Subtypes::EffsFptPartition, "effs" },
    { Subtypes::UnknownFptPartition, "unknown" }, { Subtypes::ZeroFptPartition, "zero" },
    { Subtypes::OneFptPartition, "one" },
};

static const SubtypeName cpdPartitionNames[] = {
    { Subtypes::ManifestCpdPartition, "manifest" },
    { Subtypes::MetadataCpdPartition, "metadata" },
    { Subtypes::KeyCpdPartition, "key" },
    { Subtypes::CodeCpdPartition, "code" },
};

static const SubtypeName startupApDataEntryNames[] = {
    { Subtypes::x86128kStartupApDataEntry, "x86-128k" },
};

static const SubtypeName directoryTableNames[] = {
    { Subtypes::PSPDirectory, "psp" },
    { Subtypes::ComboDirectory, "combo" },
    { Subtypes::BIOSDirectory, "bios" },
    { Subtypes::ISHDirectory, "ish" },
    { Subtypes::FirmwareEntryTable, "firmware-entry" },
};

static const SubtypeName directoryTableEntryNames[] = {
    { Subtypes::PSPDirectory, "psp" },
    { Subtypes::ComboDirectory, "combo" },
    { Subtypes::BIOSDirectory, "bios" },
};

static const SubtypeName directoryRegionNames[] = {
    { Subtypes::PspL1DirectoryRegion, "psp-l1" },
    { Subtypes::PspL2DirectoryRegion, "psp-l2" },
    { Subtypes::BiosL1DirectoryRegion, "bios-l1" },
    { Subtypes::BiosL2DirectoryRegion, "bios-l2" },
};

static const SubtypeName pspFileNames[] = {
    { Subtypes::PSPDirectory, "psp" },
    { Subtypes::BIOSDirectory, "bios" },
    { Subtypes::AnyDirectory, "any" },
    { Subtypes::UnlistedPspFile, "unlisted" },
};

static const SubtypeName acpiTableNames[] = {
    { Subtypes::AmlAcpiTable, "aml" },
    { Subtypes::DataAcpiTable, "data" },
    { Subtypes::FacsAcpiTable, "facs" },
};

static const SubtypeName flashDescriptorNames[] = {
    { Subtypes::MainFlashDescriptor, "main" },
    { Subtypes::BackupFlashDescriptor, "backup" },
    { Subtypes::SpareFlashDescriptor, "spare" },
};

static const SubtypeName executableImageNames[] = {
    { Subtypes::Pe32ExecutableImage, "pe32" },
    { Subtypes::TeExecutableImage, "te" },
};

static const SubtypeName intelAcmNames[] = {
    { Subtypes::TxtAcm, "txt" },
    { Subtypes::StartupAcm, "startup" },
    { Subtypes::BootGuardAcm, "boot-guard" },
};

static const SubtypeName controllerFirmwareNames[] = {
    { Subtypes::SmscControllerFirmware, "smsc" },       { Subtypes::MicrochipControllerFirmware, "microchip" },
    { Subtypes::IteControllerFirmware, "ite" },         { Subtypes::EneControllerFirmware, "ene" },
    { Subtypes::NuvotonControllerFirmware, "nuvoton" }, { Subtypes::AmdControllerFirmware, "amd" },
    { Subtypes::HuaweiControllerFirmware, "huawei" },   { Subtypes::HpControllerFirmware, "hp" },
    { Subtypes::InsydeControllerFirmware, "insyde" },   { Subtypes::AsusControllerFirmware, "asus" },
    { Subtypes::CypressControllerFirmware, "cypress" }, { Subtypes::InfineonControllerFirmware, "infineon" },
    { Subtypes::TiControllerFirmware, "ti" },           { Subtypes::ParadeControllerFirmware, "parade" },
    { Subtypes::IntelControllerFirmware, "intel" },     { Subtypes::UnknownControllerFirmware, "unknown" },
    { Subtypes::ControllerFirmwareLoader, "loader" },   { Subtypes::ControllerFirmwareParts, "parts" },
    { Subtypes::ControllerFirmwarePart, "part" },       { Subtypes::ControllerFirmwarePage, "page" },
};

static const SubtypeName pfrBlockNames[] = {
    { Subtypes::UnknownPfrBlock, "unknown" },
    { Subtypes::PlatformManifestPfrBlock, "platform-manifest" },
    { Subtypes::VolumeManifestPfrBlock, "volume-manifest" },
    { Subtypes::UpdateCapsulePfrBlock, "update-capsule" },
    { Subtypes::AttestationManifestPfrBlock, "attestation-manifest" },
    { Subtypes::ControllerCapsulePfrBlock, "controller-capsule" },
    { Subtypes::BmcManifestPfrBlock, "bmc-manifest" },
    { Subtypes::BmcCapsulePfrBlock, "bmc-capsule" },
};

static const SubtypeName pictureNames[] = {
    { Subtypes::WebpPicture, "webp" }, { Subtypes::GifPicture, "gif" },   { Subtypes::PcxPicture, "pcx" },
    { Subtypes::TgaPicture, "tga" },   { Subtypes::JpegPicture, "jpeg" }, { Subtypes::BmpPicture, "bmp" },
    { Subtypes::PngPicture, "png" },
};

static const SubtypeName meModuleNames[] = {
    { Subtypes::ManifestMeModule, "manifest" },
    { Subtypes::ChunkTableMeModule, "chunk-table" },
    { Subtypes::HuffmanDataMeModule, "huffman-data" },
    { Subtypes::CodeMeModule, "code" },
};

static const SubtypeName meManifestEntryNames[] = {
    { Subtypes::ModuleMeManifestEntry, "module" },
    { Subtypes::ExtensionMeManifestEntry, "extension" },
};

static const SubtypeName pfrBlockEntryNames[] = {
    { Subtypes::DefinitionPfrBlockEntry, "definition" },
    { Subtypes::MeasurementPfrBlockEntry, "measurement" },
    { Subtypes::UpdatePagesPfrBlockEntry, "update-pages" },
};

static const SubtypeName controllerDirectoryNames[] = {
    { Subtypes::MicrochipControllerTable, "microchip" },
};

static const SubtypeName biosInfoEntryNames[] = {
    { Subtypes::UnknownBiosInfoEntry, "unknown" },     { Subtypes::IbbBiosInfoEntry, "ibb" },
    { Subtypes::PostIbbBiosInfoEntry, "post-ibb" },    { Subtypes::NotInFitBiosInfoEntry, "not-in-fit" },
    { Subtypes::MicrocodeBiosInfoEntry, "microcode" }, { Subtypes::AcmBiosInfoEntry, "acm" },
    { Subtypes::ManifestBiosInfoEntry, "manifest" },   { Subtypes::PolicyBiosInfoEntry, "policy" },
    { Subtypes::UnusedBiosInfoEntry, "unused" },
};

static const SubtypeName amiRomLayoutEntryNames[] = {
    { Subtypes::UnknownAmiRomArea, "unknown" },
    { Subtypes::VolumeAmiRomArea, "volume" },
    { Subtypes::DataAmiRomArea, "data" },
};

static const SubtypeName hpBootBlockNames[] = {
    { Subtypes::BackupHpBootBlock, "backup" },
    { Subtypes::SignatureHpBootBlock, "signature" },
};

static const SubtypeName fspInfoHeaderNames[] = {
    { Subtypes::UnknownFspInfoHeader, "unknown" }, { Subtypes::WholeFspInfoHeader, "whole" },
    { Subtypes::FspTInfoHeader, "fsp-t" },         { Subtypes::FspMInfoHeader, "fsp-m" },
    { Subtypes::FspSInfoHeader, "fsp-s" },         { Subtypes::FspOInfoHeader, "fsp-o" },
};

static const SubtypeName amiDmiStoreNames[] = {
    { Subtypes::FourByteRecordsAmiDmiStore, "four-byte-records" },
    { Subtypes::SixByteRecordsAmiDmiStore, "six-byte-records" },
    { Subtypes::SevenByteRecordsAmiDmiStore, "seven-byte-records" },
    { Subtypes::NineByteRecordsAmiDmiStore, "nine-byte-records" },
};

static const SubtypeName fspSettingsNames[] = {
    { Subtypes::FspTSettings, "fsp-t" },
    { Subtypes::FspMSettings, "fsp-m" },
    { Subtypes::FspSSettings, "fsp-s" },
};

static const SubtypeName ppamManifestNames[] = {
    { Subtypes::SignedPpamManifest, "signed" },
    { Subtypes::UnsignedPpamManifest, "unsigned" },
};

static const SubtypeName cbfsFileNames[] = {
    { CBFS_FILE_DELETED, "deleted" },
    { CBFS_FILE_BOOT_BLOCK, "boot-block" },
    { CBFS_FILE_MASTER_HEADER, "master-header" },
    { CBFS_FILE_CACHE, "cache" },
    { CBFS_FILE_OLD_STAGE, "old-stage" },
    { CBFS_FILE_STAGE, "stage" },
    { CBFS_FILE_PAYLOAD, "payload" },
    { CBFS_FILE_FIT_PAYLOAD, "fit-payload" },
    { CBFS_FILE_OPTION_ROM, "option-rom" },
    { CBFS_FILE_BOOT_SPLASH, "boot-splash" },
    { CBFS_FILE_RAW, "raw" },
    { CBFS_FILE_VSA, "vsa" },
    { CBFS_FILE_MBI, "mbi" },
    { CBFS_FILE_MICROCODE, "microcode" },
    { CBFS_FILE_INTEL_FIT, "intel-fit" },
    { CBFS_FILE_FSP, "fsp" },
    { CBFS_FILE_MRC, "mrc" },
    { CBFS_FILE_MMA, "mma" },
    { CBFS_FILE_EFI, "efi" },
    { CBFS_FILE_STRUCTURE, "structure" },
    { CBFS_FILE_AMD_FIRMWARE, "amd-firmware" },
    { CBFS_FILE_CMOS_DEFAULT, "cmos-default" },
    { CBFS_FILE_SPD, "spd" },
    { CBFS_FILE_MRC_CACHE, "mrc-cache" },
    { CBFS_SUBTYPE_CMOS_LAYOUT, "cmos-layout" },
    { CBFS_SUBTYPE_EMPTY, "empty" },
};

static const SubtypeName cbfsPayloadSegmentNames[] = {
    { Subtypes::CodeCbfsPayloadSegment, "code" },
    { Subtypes::DataCbfsPayloadSegment, "data" },
    { Subtypes::UnknownCbfsPayloadSegment, "unknown" },
};

static const SubtypeName var2EntryNames[] = {
    { Subtypes::GroupVar2Entry, "group" },
    { Subtypes::VariableVar2Entry, "variable" },
};

static const SubtypeName amiBootGuardSettingsNames[] = {
    { Subtypes::PrimaryAmiBootGuardSettings, "primary" },
    { Subtypes::BackupAmiBootGuardSettings, "backup" },
};

static const TypeName typeNames[] = {
    { Types::Capsule, "capsule", capsuleNames, countOf(capsuleNames) },
    { Types::Image, "image", imageNames, countOf(imageNames) },
    { Types::Region, "region", regionNames, countOf(regionNames) },
    { Types::Padding, "padding", paddingNames, countOf(paddingNames) },
    { Types::Volume, "volume", volumeNames, countOf(volumeNames) },
    { Types::File, "file", fileNames, countOf(fileNames) },
    { Types::Section, "section", sectionNames, countOf(sectionNames) },
    { Types::FreeSpace, "free-space", NULL, 0 },
    { Types::VssStore, "vss-store", NULL, 0 },
    { Types::Vss2Store, "vss2-store", NULL, 0 },
    { Types::FtwStore, "ftw-store", NULL, 0 },
    { Types::FdcStore, "fdc-store", NULL, 0 },
    { Types::SysFStore, "sysf-store", NULL, 0 },
    { Types::EvsaStore, "evsa-store", NULL, 0 },
    { Types::PhoenixFlashMapStore, "phoenix-flash-map-store", NULL, 0 },
    { Types::InsydeFlashDeviceMapStore, "insyde-flash-device-map-store", NULL, 0 },
    { Types::DellDvarStore, "dell-dvar-store", NULL, 0 },
    { Types::CmdbStore, "cmdb-store", NULL, 0 },
    { Types::NvarGuidStore, "nvar-guid-store", NULL, 0 },
    { Types::NvarEntry, "nvar-entry", nvarEntryNames, countOf(nvarEntryNames) },
    { Types::VssEntry, "vss-entry", vssEntryNames, countOf(vssEntryNames) },
    { Types::SysFEntry, "sysf-entry", sysFEntryNames, countOf(sysFEntryNames) },
    { Types::EvsaEntry, "evsa-entry", evsaEntryNames, countOf(evsaEntryNames) },
    { Types::PhoenixFlashMapEntry, "phoenix-flash-map-entry", phoenixFlashMapEntryNames,
      countOf(phoenixFlashMapEntryNames) },
    { Types::InsydeFlashDeviceMapEntry, "insyde-flash-device-map-entry", NULL, 0 },
    { Types::DellDvarEntry, "dell-dvar-entry", dellDvarEntryNames, countOf(dellDvarEntryNames) },
    { Types::IntelMicrocode, "intel-microcode", NULL, 0 },
    { Types::SlicData, "slic-data", slicDataNames, countOf(slicDataNames) },
    { Types::IfwiHeader, "ifwi-header", ifwiHeaderNames, countOf(ifwiHeaderNames) },
    { Types::IfwiPartition, "ifwi-partition", ifwiPartitionNames, countOf(ifwiPartitionNames) },
    { Types::FptStore, "fpt-store", fptStoreNames, countOf(fptStoreNames) },
    { Types::FptEntry, "fpt-entry", fptEntryNames, countOf(fptEntryNames) },
    { Types::FptPartition, "fpt-partition", fptPartitionNames, countOf(fptPartitionNames) },
    { Types::BpdtStore, "bpdt-store", NULL, 0 },
    { Types::BpdtEntry, "bpdt-entry", NULL, 0 },
    { Types::BpdtPartition, "bpdt-partition", NULL, 0 },
    { Types::CpdStore, "cpd-store", NULL, 0 },
    { Types::CpdEntry, "cpd-entry", NULL, 0 },
    { Types::CpdPartition, "cpd-partition", cpdPartitionNames, countOf(cpdPartitionNames) },
    { Types::CpdExtension, "cpd-extension", NULL, 0 },
    { Types::CpdExtensionEntry, "cpd-extension-entry", NULL, 0 },
    { Types::StartupApDataEntry, "startup-ap-data-entry", startupApDataEntryNames,
      countOf(startupApDataEntryNames) },
    { Types::DirectoryTable, "directory-table", directoryTableNames, countOf(directoryTableNames) },
    { Types::DirectoryTableEntry, "directory-table-entry", directoryTableEntryNames,
      countOf(directoryTableEntryNames) },
    { Types::AmdMicrocode, "amd-microcode", NULL, 0 },
    { Types::DirectoryRegion, "directory-region", directoryRegionNames, countOf(directoryRegionNames) },
    { Types::PspFile, "psp-file", pspFileNames, countOf(pspFileNames) },
    { Types::AcpiTable, "acpi-table", acpiTableNames, countOf(acpiTableNames) },
    { Types::FlashDescriptor, "flash-descriptor", flashDescriptorNames, countOf(flashDescriptorNames) },
    { Types::ExecutableImage, "executable-image", executableImageNames, countOf(executableImageNames) },
    { Types::MePartition, "me-partition", fptPartitionNames, countOf(fptPartitionNames) },
    { Types::IntelAcm, "intel-acm", intelAcmNames, countOf(intelAcmNames) },
    { Types::BootGuardKeyManifest, "boot-guard-key-manifest", NULL, 0 },
    { Types::ControllerFirmware, "controller-firmware", controllerFirmwareNames,
      countOf(controllerFirmwareNames) },
    { Types::PfrBlock, "pfr-block", pfrBlockNames, countOf(pfrBlockNames) },
    { Types::OptionRom, "option-rom", NULL, 0 },
    { Types::VideoBiosTable, "video-bios-table", NULL, 0 },
    { Types::Picture, "picture", pictureNames, countOf(pictureNames) },
    { Types::BootPolicyElement, "boot-policy-element", NULL, 0 },
    { Types::MeModule, "me-module", meModuleNames, countOf(meModuleNames) },
    { Types::MeManifestEntry, "me-manifest-entry", meManifestEntryNames, countOf(meManifestEntryNames) },
    { Types::PfrBlockEntry, "pfr-block-entry", pfrBlockEntryNames, countOf(pfrBlockEntryNames) },
    { Types::ControllerDirectory, "controller-directory", controllerDirectoryNames,
      countOf(controllerDirectoryNames) },
    { Types::ControllerDirectoryEntry, "controller-directory-entry", controllerDirectoryNames,
      countOf(controllerDirectoryNames) },
    { Types::ControllerManifest, "controller-manifest", controllerDirectoryNames,
      countOf(controllerDirectoryNames) },
    { Types::ControllerRangeList, "controller-range-list", controllerDirectoryNames,
      countOf(controllerDirectoryNames) },
    { Types::ControllerBiosVersion, "controller-bios-version", controllerDirectoryNames,
      countOf(controllerDirectoryNames) },
    { Types::BiosInfoTable, "bios-info-table", NULL, 0 },
    { Types::BiosInfoEntry, "bios-info-entry", biosInfoEntryNames, countOf(biosInfoEntryNames) },
    { Types::EmbeddedControllerFirmware, "embedded-controller-firmware", controllerFirmwareNames,
      countOf(controllerFirmwareNames) },
    { Types::SuperIoFirmware, "super-io-firmware", controllerFirmwareNames, countOf(controllerFirmwareNames) },
    { Types::KeyboardControllerFirmware, "keyboard-controller-firmware", controllerFirmwareNames,
      countOf(controllerFirmwareNames) },
    { Types::UsbControllerFirmware, "usb-controller-firmware", controllerFirmwareNames,
      countOf(controllerFirmwareNames) },
    { Types::UsbcControllerFirmware, "usbc-controller-firmware", controllerFirmwareNames,
      countOf(controllerFirmwareNames) },
    { Types::ChipsetFirmware, "chipset-firmware", controllerFirmwareNames, countOf(controllerFirmwareNames) },
    { Types::AmiRomLayout, "ami-rom-layout", NULL, 0 },
    { Types::AmiRomLayoutEntry, "ami-rom-layout-entry", amiRomLayoutEntryNames, countOf(amiRomLayoutEntryNames) },
    { Types::HpVolumeBlock, "hp-volume-block", NULL, 0 },
    { Types::InsydeStoredFile, "insyde-stored-file", NULL, 0 },
    { Types::InsydeSoftwareList, "insyde-software-list", NULL, 0 },
    { Types::InsydeVersionTable, "insyde-version-table", NULL, 0 },
    { Types::InsydeDmiStore, "insyde-dmi-store", NULL, 0 },
    { Types::InsydeDmiEntry, "insyde-dmi-entry", NULL, 0 },
    { Types::PhoenixFlashDirectory, "phoenix-flash-directory", NULL, 0 },
    { Types::PhoenixFlashDirectoryEntry, "phoenix-flash-directory-entry", NULL, 0 },
    { Types::PhoenixVariableStore, "phoenix-variable-store", NULL, 0 },
    { Types::PhoenixVariableEntry, "phoenix-variable-entry", NULL, 0 },
    { Types::PhoenixBlockDirectory, "phoenix-block-directory", NULL, 0 },
    { Types::NsdbStore, "nsdb-store", NULL, 0 },
    { Types::NsdbEntry, "nsdb-entry", NULL, 0 },
    { Types::FspManifest, "fsp-manifest", NULL, 0 },
    { Types::AsusBackupStore, "asus-backup-store", NULL, 0 },
    { Types::DellHashTable, "dell-hash-table", NULL, 0 },
    { Types::DellHashTableEntry, "dell-hash-table-entry", NULL, 0 },
    { Types::DellEccTable, "dell-ecc-table", NULL, 0 },
    { Types::DellRecordTable, "dell-record-table", NULL, 0 },
    { Types::DellSistBlock, "dell-sist-block", NULL, 0 },
    { Types::FujitsuPackedData, "fujitsu-packed-data", NULL, 0 },
    { Types::HpBootBlock, "hp-boot-block", hpBootBlockNames, countOf(hpBootBlockNames) },
    { Types::HpSignaturePage, "hp-signature-page", NULL, 0 },
    { Types::HpCopyTable, "hp-copy-table", NULL, 0 },
    { Types::HpFlashLog, "hp-flash-log", NULL, 0 },
    { Types::HpVersionBlock, "hp-version-block", NULL, 0 },
    { Types::HpRangeTable, "hp-range-table", NULL, 0 },
    { Types::HpRangeTableEntry, "hp-range-table-entry", NULL, 0 },
    { Types::HpRomLayout, "hp-rom-layout", NULL, 0 },
    { Types::HpRomLayoutEntry, "hp-rom-layout-entry", NULL, 0 },
    { Types::LenvStore, "lenv-store", NULL, 0 },
    { Types::LenvEntry, "lenv-entry", NULL, 0 },
    { Types::LenovoFlashMap, "lenovo-flash-map", NULL, 0 },
    { Types::LenovoFlashMapEntry, "lenovo-flash-map-entry", NULL, 0 },
    { Types::LenovoAreaTable, "lenovo-area-table", NULL, 0 },
    { Types::LenovoAreaTableEntry, "lenovo-area-table-entry", NULL, 0 },
    { Types::LenovoArea, "lenovo-area", NULL, 0 },
    { Types::LenovoVpd, "lenovo-vpd", NULL, 0 },
    { Types::SonyPicture, "sony-picture", NULL, 0 },
    { Types::AmiMicrocodeTable, "ami-microcode-table", NULL, 0 },
    { Types::BootGuardBootPolicy, "boot-guard-boot-policy", NULL, 0 },
    { Types::IntelFit, "intel-fit", NULL, 0 },
    { Types::IntelFitEntry, "intel-fit-entry", NULL, 0 },
    { Types::PlatformBootPolicy, "platform-boot-policy", NULL, 0 },
    { Types::FasrManifest, "fasr-manifest", NULL, 0 },
    { Types::PcdDatabase, "pcd-database", NULL, 0 },
    { Types::FspInfoHeader, "fsp-info-header", fspInfoHeaderNames, countOf(fspInfoHeaderNames) },
    { Types::ImageDescriptor, "image-descriptor", NULL, 0 },
    { Types::FmpPayload, "fmp-payload", NULL, 0 },
    { Types::PhoenixCmosMap, "phoenix-cmos-map", NULL, 0 },
    { Types::PhoenixCmosVariable, "phoenix-cmos-variable", NULL, 0 },
    { Types::AmiFirmwareId, "ami-firmware-id", NULL, 0 },
    { Types::BiosId, "bios-id", NULL, 0 },
    { Types::DefaultSettings, "default-settings", NULL, 0 },
    { Types::SurfaceRegionList, "surface-region-list", NULL, 0 },
    { Types::SurfaceRegionListEntry, "surface-region-list-entry", NULL, 0 },
    { Types::PowerUnitFirmware, "power-unit-firmware", controllerFirmwareNames, countOf(controllerFirmwareNames) },
    { Types::ImdDirectory, "imd-directory", NULL, 0 },
    { Types::ImdRecord, "imd-record", NULL, 0 },
    { Types::AbsoluteAgent, "absolute-agent", NULL, 0 },
    { Types::SmbiosTable, "smbios-table", NULL, 0 },
    { Types::SmbiosStructure, "smbios-structure", NULL, 0 },
    { Types::AmiDmiStore, "ami-dmi-store", amiDmiStoreNames, countOf(amiDmiStoreNames) },
    { Types::AmiDmiEntry, "ami-dmi-entry", NULL, 0 },
    { Types::DellWlanFirmware, "dell-wlan-firmware", NULL, 0 },
    { Types::AptioCapsuleHeader, "aptio-capsule-header", NULL, 0 },
    { Types::FspSettings, "fsp-settings", fspSettingsNames, countOf(fspSettingsNames) },
    { Types::PpamModule, "ppam-module", NULL, 0 },
    { Types::PpamManifest, "ppam-manifest", ppamManifestNames, countOf(ppamManifestNames) },
    { Types::AmiSignOn, "ami-sign-on", NULL, 0 },
    { Types::DellComponent, "dell-component", NULL, 0 },
    { Types::VolumeTemplate, "volume-template", NULL, 0 },
    { Types::CorebootFlashMap, "coreboot-flash-map", NULL, 0 },
    { Types::CorebootFlashMapArea, "coreboot-flash-map-area", NULL, 0 },
    { Types::CbfsFileSystem, "cbfs-file-system", NULL, 0 },
    { Types::CbfsFile, "cbfs-file", cbfsFileNames, countOf(cbfsFileNames) },
    { Types::CbfsPayloadSegment, "cbfs-payload-segment", cbfsPayloadSegmentNames,
      countOf(cbfsPayloadSegmentNames) },
    { Types::CorebootArchive, "coreboot-archive", NULL, 0 },
    { Types::CorebootArchiveFile, "coreboot-archive-file", NULL, 0 },
    { Types::Sound, "sound", NULL, 0 },
    { Types::DellVolumeHashTable, "dell-volume-hash-table", NULL, 0 },
    { Types::DellVolumeHashTableEntry, "dell-volume-hash-table-entry", NULL, 0 },
    { Types::HpHashTable, "hp-hash-table", NULL, 0 },
    { Types::HpHashTableEntry, "hp-hash-table-entry", NULL, 0 },
    { Types::AmiHashedRomLayout, "ami-hashed-rom-layout", NULL, 0 },
    { Types::AmiHashedRomLayoutEntry, "ami-hashed-rom-layout-entry", amiRomLayoutEntryNames,
      countOf(amiRomLayoutEntryNames) },
    { Types::LenovoTcpaBlock, "lenovo-tcpa-block", NULL, 0 },
    { Types::LenovoTcpaRecord, "lenovo-tcpa-record", NULL, 0 },
    { Types::BiosGuardScript, "bios-guard-script", NULL, 0 },
    { Types::HpHashTableSignature, "hp-hash-table-signature", NULL, 0 },
    { Types::CseFileSystem, "cse-file-system", NULL, 0 },
    { Types::CseFile, "cse-file", NULL, 0 },
    { Types::VbootBlock, "vboot-block", NULL, 0 },
    { Types::VbootGbb, "vboot-gbb", NULL, 0 },
    { Types::QualcommImage, "qualcomm-image", NULL, 0 },
    { Types::ElfHeaders, "elf-headers", NULL, 0 },
    { Types::ElfSegment, "elf-segment", NULL, 0 },
    { Types::QualcommHashSegment, "qualcomm-hash-segment", NULL, 0 },
    { Types::CpdVersion, "cpd-version", NULL, 0 },
    { Types::SecureBootKeys, "secure-boot-keys", NULL, 0 },
    { Types::SignatureList, "signature-list", NULL, 0 },
    { Types::Certificate, "certificate", NULL, 0 },
    { Types::PublicKey, "public-key", NULL, 0 },
    { Types::ApcbBlock, "apcb-block", NULL, 0 },
    { Types::ApcbGroup, "apcb-group", NULL, 0 },
    { Types::ApcbEntry, "apcb-entry", NULL, 0 },
    { Types::FujitsuFlashMap, "fujitsu-flash-map", NULL, 0 },
    { Types::FujitsuFlashMapEntry, "fujitsu-flash-map-entry", NULL, 0 },
    { Types::LenovoTpmFirmware, "lenovo-tpm-firmware", NULL, 0 },
    { Types::DstrPage, "dstr-page", NULL, 0 },
    { Types::Var2Store, "var2-store", NULL, 0 },
    { Types::Var2Entry, "var2-entry", var2EntryNames, countOf(var2EntryNames) },
    { Types::PictureList, "picture-list", NULL, 0 },
    { Types::HpVolumeSignature, "hp-volume-signature", NULL, 0 },
    { Types::GpnvStore, "gpnv-store", NULL, 0 },
    { Types::GpnvBlock, "gpnv-block", NULL, 0 },
    { Types::HpBootCopyMark, "hp-boot-copy-mark", NULL, 0 },
    { Types::AmiBootGuardSettings, "ami-boot-guard-settings", amiBootGuardSettingsNames,
      countOf(amiBootGuardSettingsNames) },
    { Types::ThunderboltFirmware, "thunderbolt-firmware", controllerFirmwareNames,
      countOf(controllerFirmwareNames) },
    { Types::AmiBiosGuardPackage, "ami-bios-guard-package", NULL, 0 },
    { Types::AmiBiosGuardPackagePart, "ami-bios-guard-package-part", NULL, 0 },
};

static const char* const unknownName = "unknown";

static const TypeName* findType(const UINT8 type)
{
    for (const TypeName & entry : typeNames) {
        if (entry.type == type)
            return &entry;
    }
    return NULL;
}

const char* utefTypeName(const UINT8 type)
{
    const TypeName* entry = findType(type);
    return entry ? entry->name : NULL;
}

UINT8 utefTypeOfName(const std::string & name)
{
    for (const TypeName & entry : typeNames) {
        if (name == entry.name)
            return entry.type;
    }
    return 0;
}

const char* utefSubtypeName(const UINT8 type, const UINT8 subtype)
{
    const TypeName* entry = findType(type);
    if (!entry || !entry->subtypes)
        return NULL;
    for (size_t i = 0; i < entry->numSubtypes; i++) {
        if (entry->subtypes[i].subtype == subtype)
            return entry->subtypes[i].name;
    }
    return unknownName;
}

bool utefSubtypeOfName(const UINT8 type, const std::string & name, UINT8 & subtype)
{
    const TypeName* entry = findType(type);
    for (size_t i = 0; entry && i < entry->numSubtypes; i++) {
        if (name != entry->subtypes[i].name)
            continue;
        subtype = entry->subtypes[i].subtype;
        return true;
    }
    return false;
}

const char* utefPackingName(const UINT8 algorithm)
{
    switch (algorithm) {
        case COMPRESSION_ALGORITHM_NONE:              return NULL;
        case COMPRESSION_ALGORITHM_EFI11:             return "efi11";
        case COMPRESSION_ALGORITHM_TIANO:             return "tiano";
        case COMPRESSION_ALGORITHM_LZMA:              return "lzma";
        case COMPRESSION_ALGORITHM_LZMA_INTEL_LEGACY: return "lzma-intel-legacy";
        case COMPRESSION_ALGORITHM_LZMAF86:           return "lzma-x86";
        case COMPRESSION_ALGORITHM_GZIP:              return "gzip";
        case COMPRESSION_ALGORITHM_ZLIB:              return "zlib";
        case COMPRESSION_ALGORITHM_BROTLI:            return "brotli";
        case COMPRESSION_ALGORITHM_LZMA_SPLIT_CODE:   return "lzma-split-code";
        case COMPRESSION_ALGORITHM_LZ4:               return "lz4";
        case COMPRESSION_ALGORITHM_ZSTD:              return "zstd";
        case COMPRESSION_ALGORITHM_HUFFMAN:           return "huffman";
        case COMPRESSION_ALGORITHM_XZ:                return "xz";
        case COMPRESSION_ALGORITHM_XOR:               return "xor";
        case COMPRESSION_ALGORITHM_CHUNKS:            return "chunks";
    }
    return unknownName;
}
