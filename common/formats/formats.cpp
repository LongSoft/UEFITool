/* formats.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The table of the formats the raw area search finds.
 */

#include "formats.h"

#include "../types.h"
#include "absolute/absolute_agent.h"
#include "amd/amd_chipset_firmware.h"
#include "ami/ami_boot_guard_settings.h"
#include "ami/ami_firmware_id.h"
#include "ami/ami_microcode_table.h"
#include "ami/ami_rom_layout.h"
#include "apple/apple_sysf.h"
#include "asus/asus_backup_store.h"
#include "asus/asus_controller_firmware.h"
#include "asus/asus_gpnv.h"
#include "controllers/cypress_firmware.h"
#include "controllers/ene_firmware.h"
#include "controllers/infineon_firmware.h"
#include "controllers/ite_firmware.h"
#include "controllers/microchip_firmware.h"
#include "controllers/microchip_manifest.h"
#include "controllers/nuvoton_firmware.h"
#include "controllers/parade_firmware.h"
#include "controllers/smsc_firmware.h"
#include "controllers/smsc_keyboard_firmware.h"
#include "controllers/ti_firmware.h"
#include "coreboot/coreboot_archive.h"
#include "coreboot/coreboot_cbfs.h"
#include "coreboot/coreboot_flash_map.h"
#include "coreboot/coreboot_gbb.h"
#include "coreboot/coreboot_vboot.h"
#include "dell/dell_dvar.h"
#include "dell/dell_hash_table.h"
#include "dell/dell_record_table.h"
#include "dell/dell_sist_block.h"
#include "dell/dell_volume_hash_table.h"
#include "dell/dell_wlan_firmware.h"
#include "fujitsu/fujitsu_packed.h"
#include "hp/hp_boot_block.h"
#include "hp/hp_boot_copy.h"
#include "hp/hp_controller_firmware.h"
#include "hp/hp_copy_table.h"
#include "hp/hp_flash_log.h"
#include "hp/hp_hash_table.h"
#include "hp/hp_hash_table_signature.h"
#include "hp/hp_range_table.h"
#include "hp/hp_signature_page.h"
#include "hp/hp_version_block.h"
#include "hp/hp_volume_blocks.h"
#include "hp/hp_volume_signature.h"
#include "huawei/huawei_controller_firmware.h"
#include "insyde/insyde_dmi_store.h"
#include "ami/ami_dmi_store.h"
#include "insyde/insyde_fdc.h"
#include "insyde/insyde_flash_device_map.h"
#include "insyde/insyde_keyboard_firmware.h"
#include "insyde/insyde_software_list.h"
#include "insyde/insyde_stored_file.h"
#include "insyde/insyde_version_table.h"
#include "intel/intel_acm.h"
#include "intel/intel_bios_guard.h"
#include "intel/intel_bios_id.h"
#include "intel/intel_boot_policy.h"
#include "intel/intel_fit.h"
#include "intel/intel_fsp.h"
#include "intel/intel_fsp_info.h"
#include "intel/intel_fsp_settings.h"
#include "intel/intel_punit_firmware.h"
#include "intel/intel_key_manifest.h"
#include "intel/intel_microcode.h"
#include "intel/intel_pfr.h"
#include "intel/intel_pfr_update.h"
#include "intel/intel_platform_boot_policy.h"
#include "intel/intel_thunderbolt_firmware.h"
#include "intel/intel_vbt.h"
#include "lenovo/lenovo_area_table.h"
#include "lenovo/lenovo_flash_map.h"
#include "lenovo/lenovo_lenv.h"
#include "lenovo/lenovo_tcpa_block.h"
#include "lenovo/lenovo_tpm_firmware.h"
#include "lenovo/lenovo_vpd.h"
#include "microsoft/microsoft_region_list.h"
#include "microsoft/microsoft_slic.h"
#include "misc/fasr_manifest.h"
#include "misc/pictures.h"
#include "misc/sounds.h"
#include "phoenix/phoenix_cmdb.h"
#include "phoenix/phoenix_evsa.h"
#include "phoenix/phoenix_flash_map.h"
#include "qualcomm/qualcomm_image.h"
#include "qualcomm/qualcomm_var2.h"
#include "sony/sony_picture.h"
#include "uefi/uefi_ftw.h"
#include "uefi/uefi_image_descriptor.h"
#include "uefi/uefi_nsdb.h"
#include "uefi/uefi_option_rom.h"
#include "uefi/uefi_pcd_database.h"
#include "uefi/uefi_startup_ap.h"
#include "uefi/uefi_volume_template.h"
#include "uefi/uefi_vss.h"

#define WHOLE_VALUE 0xFFFFFFFF // The mask of a format that all bits of its value mark

// clang-format off
static const RawAreaFormat formatTable[] = {
    // Value, its mask and offset, item type, alignment, size, parse
    // Other formats start with the small numbers of Fujitsu's too, so it goes in front of them
    { FUJITSU_PACKED_VALUE, FUJITSU_PACKED_VALUE_MASK, 0, Types::FujitsuPackedData, 0,
      fujitsuPackedSize, parseFujitsuPacked },
    { AMI_BOOT_GUARD_SETTINGS_VALUE, WHOLE_VALUE, 0, Types::AmiBootGuardSettings, 0,
      amiBootGuardSettingsSize, parseAmiBootGuardSettings },
    { AMI_FIRMWARE_ID_SIGNATURE, WHOLE_VALUE, 0, Types::AmiFirmwareId, 0,
      amiFirmwareIdSize, parseAmiFirmwareId },
    { AMI_MICROCODE_TABLE_SIGNATURE, WHOLE_VALUE, 0, Types::AmiMicrocodeTable, 0,
      amiMicrocodeTableSize, parseAmiMicrocodeTable },
    { AMI_ROM_LAYOUT_SIGNATURE, WHOLE_VALUE, 0, Types::AmiRomLayout, 0,
      amiRomLayoutSize, parseAmiRomLayout },
    { ASUS_BACKUP_SIGNATURE, WHOLE_VALUE, 0, Types::AsusBackupStore, 0,
      asusBackupStoreSize, parseAsusBackupStore },
    { ASUS_GPNV_SIGNATURE, WHOLE_VALUE, 0, Types::GpnvStore, 0,
      asusGpnvSize, parseAsusGpnv },
    { COREBOOT_ARCHIVE_SIGNATURE, WHOLE_VALUE, 0, Types::CorebootArchive, 0,
      corebootArchiveSize, parseCorebootArchive },
    { CBFS_FILE_SIGNATURE, WHOLE_VALUE, 0, Types::CbfsFileSystem, 0,
      cbfsSize, parseCbfs },
    { COREBOOT_FLASH_MAP_SIGNATURE, WHOLE_VALUE, 0, Types::CorebootFlashMap, 0,
      corebootFlashMapSize, parseCorebootFlashMap },
    { VBOOT_KEY_BLOCK_VALUE, WHOLE_VALUE, 0, Types::VbootBlock, 0,
      vbootBlockSize, parseVbootBlock },
    { VBOOT_GBB_SIGNATURE, WHOLE_VALUE, 0, Types::VbootGbb, 0,
      vbootGbbSize, parseVbootGbb },
    { DELL_HASH_TABLE_SIGNATURE, WHOLE_VALUE, DELL_SIGNATURE_SIZE, Types::DellHashTable, 0,
      dellHashTableSize, parseDellHashTable },
    { DELL_HASH_TABLE_SIGNATURE, WHOLE_VALUE, 0, Types::DellHashTable, 0,
      dellEmptyHashTableSize, parseDellEmptyHashTable },
    { DELL_RECORD_TABLE_GUID_VALUE, WHOLE_VALUE, DELL_RECORD_TABLE_GUID_OFFSET, Types::DellRecordTable, 0,
      dellRecordTableSize, parseDellRecordTable },
    { DELL_SIST_SIGNATURE, WHOLE_VALUE, DELL_SIGNATURE_SIZE, Types::DellSistBlock, 0,
      dellSistBlockSize, parseDellSistBlock },
    { (UINT32)DELL_VOLUME_HASH_TABLE_SIGNATURE, WHOLE_VALUE, 0, Types::DellVolumeHashTable, 0,
      dellVolumeHashTableSize, parseDellVolumeHashTable },
    { DELL_WLAN_FIRMWARE_SIGNATURE, WHOLE_VALUE, 0, Types::DellWlanFirmware, 0, dellWlanFirmwareSize,
      parseDellWlanFirmware },
    { HP_BOOT_BLOCK_VALUE, WHOLE_VALUE, 0, Types::HpBootBlock, 0,
      hpBootBlockSize, parseHpBootBlock },
    { HP_BOOT_BLOCK_VALUE2, WHOLE_VALUE, 0, Types::HpBootCopyMark, 0,
      hpBootCopyMarkSize, parseHpBootCopyMark },
    { HP_BOOT_BLOCK_VALUE2, WHOLE_VALUE, 0, Types::HpBootBlock, 0,
      hpBootBlockSize, parseHpBootBlock },
    { HP_COPY_TABLE_VALUE, HP_COPY_TABLE_VALUE_MASK, 0, Types::HpCopyTable, 0,
      hpCopyTableSize, parseHpCopyTable },
    { HP_FLASH_LOG_VALUE, WHOLE_VALUE, 0, Types::HpFlashLog, 0,
      hpFlashLogSize, parseHpFlashLog },
    { HP_HASH_TABLE_VALUE, WHOLE_VALUE, HP_HASH_TABLE_VALUE_OFFSET, Types::HpHashTable, 0,
      hpHashTableSize, parseHpHashTable },
    { HP_HASH_TABLE_SIGNATURE_VALUE, WHOLE_VALUE, HP_HASH_TABLE_SIGNATURE_VALUE_OFFSET,
      Types::HpHashTableSignature, 0,
      hpHashTableSignatureSize, parseHpHashTableSignature },
    { HP_SIGNATURE_PAGE_VALUE, WHOLE_VALUE, 0, Types::HpSignaturePage, 0,
      hpSignaturePageSize, parseHpSignaturePage },
    { HP_RANGE_SIGNATURE_2048, HP_RANGE_SIGNATURE_MASK, offsetof(HP_RANGE_TABLE_START, SignatureSize),
      Types::HpRangeTable, 0,
      hpRangeTableSize, parseHpRangeTable },
    { HP_VERSION_SIGNATURE, WHOLE_VALUE, HP_SIGNATURE_SIZE, Types::HpVolumeSignature, 0,
      hpVolumeSignatureSize, parseHpVolumeSignature },
    { HP_VERSION_SIGNATURE, WHOLE_VALUE, 0, Types::HpVersionBlock, 0,
      hpVersionBlockSize, parseHpVersionBlock },
    { HP_HS2_SIGNATURE, WHOLE_VALUE, 0, Types::HpVolumeBlock, 0,
      hpVolumeBlockSize, parseHpVolumeBlock },
    { HP_HCS_SIGNATURE, WHOLE_VALUE, 0, Types::HpVolumeBlock, 0,
      hpVolumeBlockSize, parseHpVolumeBlock },
    { HP_HSS_SIGNATURE, WHOLE_VALUE, 0, Types::HpVolumeBlock, 0,
      hpVolumeBlockSize, parseHpVolumeBlock },
    { INSYDE_DMI_STORE_SIGNATURE, WHOLE_VALUE, 0, Types::InsydeDmiStore, 0,
      insydeDmiStoreSize, parseInsydeDmiStore },
    { AMI_DMI_STORE_SIGNATURE, WHOLE_VALUE, 0, Types::AmiDmiStore, 0, amiDmiStoreSize, parseAmiDmiStore },
    { INSYDE_FLASH_DEVICE_MAP_SIGNATURE, WHOLE_VALUE, 0, Types::InsydeFlashDeviceMapStore, 0,
      insydeFlashDeviceMapSize, parseInsydeFlashDeviceMap },
    { INSYDE_SOFTWARE_LIST_SIGNATURE, WHOLE_VALUE, 0, Types::InsydeSoftwareList, 0,
      insydeSoftwareListSize, parseInsydeSoftwareList },
    { ABSOLUTE_AGENT_VALUE, WHOLE_VALUE, offsetof(ABSOLUTE_AGENT_HEADER, Unknown), Types::AbsoluteAgent, 0,
      absoluteAgentSize, parseAbsoluteAgent },
    { INSYDE_FILE_SIGNATURE, WHOLE_VALUE, 0, Types::InsydeStoredFile, 0,
      insydeStoredFileSize, parseInsydeStoredFile },
    { INSYDE_VERSION_TABLE_VALUE, WHOLE_VALUE, 0, Types::InsydeVersionTable, 0,
      insydeVersionTableSize, parseInsydeVersionTable },
    { VIDEO_BIOS_TABLE_SIGNATURE, WHOLE_VALUE, 0, Types::VideoBiosTable, 0,
      intelVbtSize, parseIntelVbt },
    { VIDEO_BIOS_TABLE_BLOCK_SIGNATURE, WHOLE_VALUE, 0, Types::VideoBiosTable, 0,
      intelVbtSize, parseIntelVbt },
    { LENOVO_AREA_TABLE_SIGNATURE, WHOLE_VALUE, 0, Types::LenovoAreaTable, 0,
      lenovoAreaTableSize, parseLenovoAreaTable },
    { LENOVO_FLASH_MAP_SIGNATURE, WHOLE_VALUE, 0, Types::LenovoFlashMap, 0,
      lenovoFlashMapSize, parseLenovoFlashMap },
    { LENV_STORE_SIGNATURE, WHOLE_VALUE, 0, Types::LenvStore, 0,
      lenovoLenvStoreSize, parseLenovoLenvStore },
    { LENOVO_TCPA_BLOCK_SIGNATURE, WHOLE_VALUE, 0, Types::LenovoTcpaBlock, 0,
      lenovoTcpaBlockSize, parseLenovoTcpaBlock },
    { LENOVO_TPM_FIRMWARE_SIGNATURE, WHOLE_VALUE, 0, Types::LenovoTpmFirmware, 0,
      lenovoTpmFirmwareSize, parseLenovoTpmFirmware },
    { LENOVO_VPD_SIGNATURE, WHOLE_VALUE, 0, Types::LenovoVpd, 0,
      lenovoVpdSize, parseLenovoVpd },
    { SURFACE_REGION_LIST_SIGNATURE, WHOLE_VALUE, 0, Types::SurfaceRegionList, 0,
      surfaceRegionListSize, parseSurfaceRegionList },
    // Their types, 0 and 1, are everywhere in other data, so it is their texts that mark them
    { SLIC_PUBKEY_MAGIC, WHOLE_VALUE, offsetof(SLIC_PUBKEY, Magic), Types::SlicData, 0,
      slicPubkeySize, parseSlicPubkey },
    { SLIC_MARKER_WINDOWS_VALUE, WHOLE_VALUE, offsetof(SLIC_MARKER, WindowsFlag), Types::SlicData, 0,
      slicMarkerSize, parseSlicMarker },
    { ELF_SIGNATURE, WHOLE_VALUE, 0, Types::QualcommImage, 0,
      qualcommImageSize, parseQualcommImage },
    { DSTR_PAGE_SIGNATURE, WHOLE_VALUE, 0, Types::Var2Store, 0,
      qualcommVar2Size, parseQualcommVar2 },
    { VAR2_STORE_SIGNATURE, WHOLE_VALUE, 0, Types::Var2Store, 0,
      qualcommVar2Size, parseQualcommVar2 },
    { BMP_SIGNATURE, BMP_SIGNATURE_MASK, 0, Types::Picture, 0,
      bmpPictureSize, parsePicture },
    { JPEG_SIGNATURE, JPEG_SIGNATURE_MASK, 0, Types::Picture, 0,
      jpegPictureSize, parsePicture },
    { PNG_SIGNATURE, WHOLE_VALUE, 0, Types::Picture, 0,
      pngPictureSize, parsePicture },
    { GIF_SIGNATURE, WHOLE_VALUE, 0, Types::Picture, 0,
      gifPictureSize, parsePicture },
    { RIFF_SIGNATURE, WHOLE_VALUE, 0, Types::Sound, 0,
      waveSoundSize, parseWaveSound },
    { RIFF_SIGNATURE, WHOLE_VALUE, 0, Types::Picture, 0,
      webpPictureSize, parsePicture },
    { SONY_PICTURE_SIGNATURE, WHOLE_VALUE, 0, Types::SonyPicture, 0,
      sonyPictureSize, parseSonyPicture },
    { PCI_EXPANSION_ROM_SIGNATURE, PCI_EXPANSION_ROM_SIGNATURE_MASK, 0, Types::OptionRom, 0,
      optionRomSize, parseOptionRom },
    { INTEL_BIOS_ID_VALUE, WHOLE_VALUE, 0, Types::BiosId, 0,
      intelBiosIdSize, parseIntelBiosId },
    { DELL_BIOS_ID_VALUE, WHOLE_VALUE, 0, Types::BiosId, 0,
      intelBiosIdSize, parseIntelBiosId },
    { PUNIT_TITLE_VALUE, WHOLE_VALUE, PUNIT_TITLE_VALUE_OFFSET, Types::PowerUnitFirmware, 0,
      intelPunitFirmwareSize, parseIntelPunitFirmware },
    { INTEL_FSP_INFO_SIGNATURE, WHOLE_VALUE, 0, Types::FspInfoHeader, 0,
      intelFspInfoSize, parseIntelFspInfo },
    { INTEL_FSP_SETTINGS_VALUE, WHOLE_VALUE, INTEL_FSP_SETTINGS_VALUE_OFFSET, Types::FspSettings, 0,
      intelFspSettingsSize, parseIntelFspSettings },
    { BIOS_GUARD_VERSION, WHOLE_VALUE, 0, Types::BiosGuardScript, 0,
      intelBiosGuardScriptSize, parseIntelBiosGuardScript },
    { UEFI_IMAGE_DESCRIPTOR_SIGNATURE, WHOLE_VALUE, 0, Types::ImageDescriptor, 0,
      uefiImageDescriptorSize, parseUefiImageDescriptor },
    { PCD_DATABASE_VALUE, WHOLE_VALUE, 0, Types::PcdDatabase, 0,
      pcdDatabaseSize, parsePcdDatabase },
    { NSDB_STORE_SIGNATURE, WHOLE_VALUE, 0, Types::NsdbStore, 0,
      nsdbStoreSize, parseNsdbStore },
    { STARTUP_AP_DATA_SIGNATURE, WHOLE_VALUE, 0, Types::StartupApDataEntry, 0,
      startupApDataSize, parseStartupApData },
    { EFI_FV_SIGNATURE, WHOLE_VALUE, EFI_FV_SIGNATURE_OFFSET, Types::VolumeTemplate, 0,
      uefiVolumeTemplateSize, parseUefiVolumeTemplate },
    { (UINT32)INTEL_FIT_SIGNATURE, WHOLE_VALUE, 0, Types::IntelFit, 0,
      intelFitSize, parseIntelFit },
    { (UINT32)INTEL_FSP_MANIFEST_SIGNATURE, WHOLE_VALUE, 0, Types::FspManifest, 0,
      intelFspManifestSize, parseIntelFspManifest },
    { PFR_BLOCK_SIGNATURE, WHOLE_VALUE, 0, Types::PfrBlock, PFR_BLOCK_ALIGNMENT,
      pfrBlockSize, parsePfrBlock },
    { PFR_UPDATE_SIGNATURE, WHOLE_VALUE, 0, Types::PfrBlockEntry, 0,
      pfrUpdatePagesSize, parsePfrUpdatePages },
    { CONTROLLER_DIRECTORY_SIGNATURE, WHOLE_VALUE, 0, Types::ControllerDirectory, 0,
      controllerDirectorySize, parseControllerDirectory },
    { CONTROLLER_MANIFEST_SIGNATURE, WHOLE_VALUE, 0, Types::ControllerManifest, 0,
      controllerManifestSize, parseControllerManifest },
    { CONTROLLER_BIOS_VERSION_SIGNATURE, WHOLE_VALUE, 0, Types::ControllerBiosVersion, 0,
      controllerBiosVersionSize, parseControllerBiosVersion },
    { CYPRESS_ROW_START, CYPRESS_ROW_START_MASK, sizeof(CYPRESS_FIRMWARE_HEADER), Types::UsbcControllerFirmware, 0,
      cypressFirmwareSize, parseCypressFirmware },
    { INFINEON_FIRMWARE_SIGNATURE, WHOLE_VALUE, INFINEON_FLASH_FIRMWARE, Types::UsbcControllerFirmware, 0,
      infineonFlashSize, parseInfineonFlash },
    { INFINEON_FIRMWARE_SIGNATURE, WHOLE_VALUE, INFINEON_FLASH_FIRMWARE_SMALL, Types::UsbcControllerFirmware, 0,
      infineonFlashSize, parseInfineonFlash },
    { INFINEON_FIRMWARE_SIGNATURE, WHOLE_VALUE, sizeof(UINT32), Types::UsbcControllerFirmware, 0,
      infineonFirmwareSize, parseInfineonFirmware },
    { THUNDERBOLT_LABEL_VALUE, WHOLE_VALUE, THUNDERBOLT_LABEL_OFFSET, Types::ThunderboltFirmware, 0,
      intelThunderboltFirmwareSize, parseIntelThunderboltFirmware },
    { TI_FIRMWARE_SIGNATURE, WHOLE_VALUE, 0, Types::UsbcControllerFirmware, 0,
      tiFirmwareSize, parseTiFirmware },
    { TI_CHAIN_SIGNATURE, WHOLE_VALUE, 0, Types::UsbcControllerFirmware, 0,
      tiChainSize, parseTiChain },
    { TI_CONFIGURATION_SIGNATURE, WHOLE_VALUE, 0, Types::UsbcControllerFirmware, 0,
      tiConfigurationSize, parseTiConfiguration },
    { PARADE_TEXT_SIGNATURE, WHOLE_VALUE, PARADE_TEXT_OFFSET, Types::UsbcControllerFirmware, 0,
      paradeFirmwareSize, parseParadeFirmware },
    { SMSC_FIRMWARE_SIGNATURE, WHOLE_VALUE, 0, Types::EmbeddedControllerFirmware, 0,
      smscFirmwareSize, parseSmscFirmware },
    { SMSC_KEYBOARD_LOADER, WHOLE_VALUE, SMSC_KEYBOARD_CODE_OFFSET, Types::KeyboardControllerFirmware, 0,
      smscKeyboardFirmwareSize, parseSmscKeyboardFirmware },
    { SMSC_KEYBOARD_LOADER2, WHOLE_VALUE, SMSC_KEYBOARD_CODE_OFFSET, Types::KeyboardControllerFirmware, 0,
      smscKeyboardFirmwareSize, parseSmscKeyboardFirmware },
    { SMSC_KEYBOARD_MAIN, WHOLE_VALUE, SMSC_KEYBOARD_CODE_OFFSET, Types::KeyboardControllerFirmware, 0,
      smscKeyboardFirmwareSize, parseSmscKeyboardFirmware },
    { SMSC_KEYBOARD_SAMSUNG, WHOLE_VALUE, SMSC_KEYBOARD_CODE_OFFSET, Types::KeyboardControllerFirmware, 0,
      smscKeyboardFirmwareSize, parseSmscKeyboardFirmware },
    { MICROCHIP_FIRMWARE_SIGNATURE, WHOLE_VALUE, 0, Types::EmbeddedControllerFirmware, 0,
      microchipFirmwareSize, parseMicrochipFirmware },
    { ITE_MARKER_SIGNATURE, WHOLE_VALUE, ITE_MARKER_OFFSET, Types::EmbeddedControllerFirmware, 0,
      iteFirmwareSize, parseIteFirmware },
    { ITE_MARKER_SIGNATURE, WHOLE_VALUE, ITE_MARKER_OFFSET2, Types::EmbeddedControllerFirmware, 0,
      iteFirmwareSize, parseIteFirmware },
    { ENE_HEADER_SIGNATURE, WHOLE_VALUE, ENE_HEADER_OFFSET, Types::EmbeddedControllerFirmware, 0,
      eneFirmwareSize, parseEneFirmware },
    { NUVOTON_FIRMWARE_SIGNATURE, WHOLE_VALUE, 0, Types::EmbeddedControllerFirmware, 0,
      nuvotonFirmwareSize, parseNuvotonFirmware },
    { HP_CONTROLLER_SIGNATURE, WHOLE_VALUE, 0, Types::ControllerFirmware, 0,
      hpControllerFirmwareSize, parseHpControllerFirmware },
    { HP_CONTROLLER_SIGNATURE, WHOLE_VALUE, 0, Types::ControllerFirmware, 0,
      hpControllerLoaderSize, parseHpControllerLoader },
    { HP_CONTROLLER_PARTS_SIGNATURE, WHOLE_VALUE, 0, Types::ControllerFirmware, 0,
      hpControllerPartsSize, parseHpControllerParts },
    { KEYBOARD_FIRMWARE_SIGNATURE, WHOLE_VALUE, 0, Types::KeyboardControllerFirmware, 0,
      keyboardFirmwareSize, parseKeyboardFirmware },
    { KEYBOARD_FIRMWARE_SIGNATURE2, KEYBOARD_FIRMWARE_SIGNATURE2_MASK, 0, Types::KeyboardControllerFirmware, 0,
      keyboardFirmwareSize, parseKeyboardFirmware },
    { INSYDE_KEYBOARD_SIGNATURE, WHOLE_VALUE, 0, Types::KeyboardControllerFirmware, 0,
      insydeKeyboardBlockSize, parseInsydeKeyboardBlock },
    { AMD_IMC_SIGNATURE, WHOLE_VALUE, AMD_IMC_MARKER_OFFSET, Types::EmbeddedControllerFirmware, 0,
      amdImcFirmwareSize, parseAmdImcFirmware },
    { AMD_XHCI_SIGNATURE, WHOLE_VALUE, AMD_XHCI_FIRST_PART_SIZE + AMD_XHCI_OFFSET, Types::UsbControllerFirmware, 0,
      amdXhciPartsSize, parseAmdXhciParts },
    { AMD_XHCI_SIGNATURE, WHOLE_VALUE, AMD_XHCI_FIRST_PART_SIZE + AMD_XHCI_OFFSET2,
      Types::UsbControllerFirmware, 0,
      amdXhciPartsSize, parseAmdXhciParts },
    { AMD_XHCI_SIGNATURE, WHOLE_VALUE, AMD_XHCI_OFFSET, Types::UsbControllerFirmware, 0,
      amdXhciFirmwareSize, parseAmdXhciFirmware },
    { AMD_XHCI_SIGNATURE, WHOLE_VALUE, AMD_XHCI_OFFSET2, Types::UsbControllerFirmware, 0,
      amdXhciFirmwareSize, parseAmdXhciFirmware },
    { AMD_PROMONTORY_SIGNATURE, WHOLE_VALUE, 0, Types::ChipsetFirmware, 0,
      amdPromontoryFirmwareSize, parseAmdPromontoryFirmware },
    { ASUS_CONTROLLER_SIGNED, WHOLE_VALUE, 0, Types::ControllerFirmware, 0,
      asusControllerFirmwareSize, parseAsusControllerFirmware },
    { ASUS_CONTROLLER_CHECKSUM, WHOLE_VALUE, 0, Types::ControllerFirmware, 0,
      asusControllerFirmwareSize, parseAsusControllerFirmware },
    { ASUS_CONTROLLER_HASHED, WHOLE_VALUE, 0, Types::ControllerFirmware, 0,
      asusControllerFirmwareSize, parseAsusControllerFirmware },
    { HUAWEI_PACKAGE_SIGNATURE, WHOLE_VALUE, 0, Types::EmbeddedControllerFirmware, 0,
      huaweiPackageSize, parseHuaweiPackage },
    { HUAWEI_AREA_SIGNATURE, WHOLE_VALUE, 0, Types::EmbeddedControllerFirmware, 0,
      huaweiAreaTableSize, parseHuaweiAreaTable },
    { HUAWEI_FIRMWARE_SIGNATURE, WHOLE_VALUE, 0, Types::EmbeddedControllerFirmware, 0,
      huaweiControllerFirmwareSize, parseHuaweiControllerFirmware },
    { INTEL_MICROCODE_HEADER_VERSION_1, WHOLE_VALUE, 0, Types::IntelMicrocode, 0,
      intelMicrocodeSize, parseIntelMicrocode },
    { INTEL_ACM_MODULE_TYPE, 0xFFFF, 0, Types::IntelAcm, 0, // The type is a UINT16
      intelAcmSize, parseIntelAcm },
    { INTEL_KEY_MANIFEST_VALUE, WHOLE_VALUE, 0, Types::BootGuardKeyManifest, 0,
      intelKeyManifestSize, parseIntelKeyManifest },
    { INTEL_BOOT_POLICY_VALUE, WHOLE_VALUE, 0, Types::BootGuardBootPolicy, 0,
      intelBootPolicySize, parseIntelBootPolicy },
    { INTEL_PLATFORM_BOOT_POLICY_BTGC_SIGNATURE, WHOLE_VALUE, sizeof(INTEL_PLATFORM_BOOT_POLICY_HEADER),
      Types::PlatformBootPolicy, 0,
      intelPlatformBootPolicySize, parseIntelPlatformBootPolicy },
    { (UINT32)FASR_MANIFEST_SIGNATURE, WHOLE_VALUE, 0, Types::FasrManifest, 0,
      fasrManifestSize, parseFasrManifest },
};
// clang-format on
const RawAreaFormats rawAreaFormats(formatTable, sizeof(formatTable) / sizeof(formatTable[0]));

// The formats some images keep volumes in, packed or not
static bool holdsVolumes(const UINT8 itemType)
{
    return itemType == Types::HpBootBlock
        || itemType == Types::FujitsuPackedData
        || itemType == Types::InsydeStoredFile;
}
const RawAreaFormats volumeContainerFormats(formatTable, sizeof(formatTable) / sizeof(formatTable[0]),
                                            holdsVolumes);

// clang-format off
static const RawAreaFormat variableStoreFormatTable[] = {
    { NVRAM_VSS_STORE_SIGNATURE, WHOLE_VALUE, 0, Types::VssStore, 0,
      vssStoreSizeInVolume, parseVssStore },
    { NVRAM_APPLE_SVS_STORE_SIGNATURE, WHOLE_VALUE, 0, Types::VssStore, 0,
      vssStoreSizeInVolume, parseVssStore },
    { NVRAM_APPLE_NSS_STORE_SIGNATURE, WHOLE_VALUE, 0, Types::VssStore, 0,
      vssStoreSizeInVolume, parseVssStore },
    { NVRAM_VSS2_AUTH_STORE_VALUE, WHOLE_VALUE, 0, Types::Vss2Store, 0,
      vssStoreSizeInVolume, parseVssStore },
    { NVRAM_VSS2_STORE_VALUE, WHOLE_VALUE, 0, Types::Vss2Store, 0,
      vssStoreSizeInVolume, parseVssStore },
    { NVRAM_FDC_STORE_VALUE, WHOLE_VALUE, 0, Types::Vss2Store, 0,
      vssStoreSizeInVolume, parseVssStore },
};
// clang-format on
const RawAreaFormats variableStoreFormats(variableStoreFormatTable,
                                          sizeof(variableStoreFormatTable) / sizeof(variableStoreFormatTable[0]));

// clang-format off
static const RawAreaFormat nvramFormatTable[] = {
    { APPLE_SYSF_STORE_SIGNATURE, WHOLE_VALUE, 0, Types::SysFStore, 0,
      appleSysfStoreSize, parseAppleSysfStore },
    { APPLE_DIAG_STORE_SIGNATURE, WHOLE_VALUE, 0, Types::SysFStore, 0,
      appleSysfStoreSize, parseAppleSysfStore },
    { PHOENIX_FLASH_MAP_SIGNATURE_START, WHOLE_VALUE, 0, Types::PhoenixFlashMapStore, 0,
      phoenixFlashMapSize, parsePhoenixFlashMap },
    { EVSA_STORE_START, EVSA_STORE_START_MASK, 0, Types::EvsaStore, 0,
      phoenixEvsaSize, parsePhoenixEvsa },
    { PHOENIX_CMDB_SIGNATURE, WHOLE_VALUE, 0, Types::CmdbStore, 0,
      phoenixCmdbSize, parsePhoenixCmdb },
    { FTW_MAIN_STORE_VALUE, WHOLE_VALUE, 0, Types::FtwStore, 0,
      ftwStoreSize, parseFtwStore },
    { FTW_WORKING_BLOCK_VALUE, WHOLE_VALUE, 0, Types::FtwStore, 0,
      ftwStoreSize, parseFtwStore },
    { INSYDE_FDC_STORE_SIGNATURE, WHOLE_VALUE, 0, Types::FdcStore, 0,
      insydeFdcSizeInVolume, parseInsydeFdc },
    { SLIC_PUBKEY_TYPE, WHOLE_VALUE, 0, Types::SlicData, 0,
      slicPubkeySize, parseSlicPubkey },
    { SLIC_MARKER_TYPE, WHOLE_VALUE, 0, Types::SlicData, 0,
      slicMarkerSize, parseSlicMarker },
    { INTEL_MICROCODE_HEADER_VERSION_1, WHOLE_VALUE, 0, Types::IntelMicrocode, 0,
      intelMicrocodeSizeInVolume, parseIntelMicrocode },
};
// clang-format on
const RawAreaFormats nvramFormats(nvramFormatTable, sizeof(nvramFormatTable) / sizeof(nvramFormatTable[0]));

// clang-format off
static const RawAreaFormat looseNvramFormatTable[] = {
    { DVAR_STORE_SIGNATURE, WHOLE_VALUE, 0, Types::DellDvarStore, 0,
      dellDvarSize, parseDellDvar },
    { INSYDE_FDC_STORE_SIGNATURE, WHOLE_VALUE, 0, Types::FdcStore, 0,
      insydeFdcSize, parseInsydeFdc },
    { NVRAM_VSS_STORE_SIGNATURE, WHOLE_VALUE, 0, Types::VssStore, 0,
      vssStoreSize, parseVssStore },
    { NVRAM_APPLE_SVS_STORE_SIGNATURE, WHOLE_VALUE, 0, Types::VssStore, 0,
      vssStoreSize, parseVssStore },
    { NVRAM_APPLE_NSS_STORE_SIGNATURE, WHOLE_VALUE, 0, Types::VssStore, 0,
      vssStoreSize, parseVssStore },
    { NVRAM_VSS2_AUTH_STORE_VALUE, WHOLE_VALUE, 0, Types::Vss2Store, 0,
      vssStoreSize, parseVssStore },
    { NVRAM_VSS2_STORE_VALUE, WHOLE_VALUE, 0, Types::Vss2Store, 0,
      vssStoreSize, parseVssStore },
    { NVRAM_FDC_STORE_VALUE, WHOLE_VALUE, 0, Types::Vss2Store, 0,
      vssStoreSize, parseVssStore },
};
// clang-format on
const RawAreaFormats looseNvramFormats(looseNvramFormatTable,
                                       sizeof(looseNvramFormatTable) / sizeof(looseNvramFormatTable[0]));

// Keeps the formats of every type
static bool keepAll(const UINT8)
{
    return true;
}

RawAreaFormats::RawAreaFormats(const RawAreaFormat* formats, const size_t count)
    : RawAreaFormats(formats, count, keepAll)
{ }

RawAreaFormats::RawAreaFormats(const RawAreaFormat* formats, const size_t count,
                               bool (*keep)(const UINT8 itemType))
{
    for (size_t i = 0; i < count; i++) {
        if (!keep(formats[i].itemType))
            continue;
        all.push_back(&formats[i]);
        for (UINT32 firstByte = 0; firstByte < BYTE_VALUES; firstByte++) {
            if ((UINT8)((firstByte ^ formats[i].value) & formats[i].mask) == 0)
                byFirstByte[firstByte].push_back(&formats[i]);
        }
    }
}

// Fills in the item if the data of the format starts at the offset
static bool findFormat(RawAreaSearch & search, const RawAreaFormat & format, const UINT32 offset,
                       RawAreaItem & item)
{
    const UINT32 size = format.size(search, offset);
    if (size == 0)
        return false;
    item.type = format.itemType;
    item.format = &format;
    item.offset = offset;
    item.size = size;
    item.alternativeSize = size;
    return true;
}

bool RawAreaFormats::find(RawAreaSearch & search, const UINT32 start, const UINT32 offset,
                          RawAreaItem & item) const
{
    UINT32 value = 0;
    if (!search.reader.read(offset, value))
        return false;
    const std::vector<const RawAreaFormat*> & formats = byFirstByte[(UINT8)value];
    for (size_t i = 0; i < formats.size(); i++) {
        const RawAreaFormat & format = *formats[i];
        if (((value ^ format.value) & format.mask) != 0 || offset < (UINT64)start + format.valueOffset)
            continue;
        if (findFormat(search, format, offset - format.valueOffset, item))
            return true;
    }
    return false;
}

bool RawAreaFormats::startAt(RawAreaSearch & search, const UINT32 offset, RawAreaItem & item) const
{
    for (size_t i = 0; i < all.size(); i++) {
        const RawAreaFormat & format = *all[i];
        UINT32 value = 0;
        if (search.reader.read((UINT64)offset + format.valueOffset, value)
            && ((value ^ format.value) & format.mask) == 0
            && findFormat(search, format, offset, item))
            return true;
    }
    return false;
}
