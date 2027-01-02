/* types.cpp

 Copyright (c) 2016, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHWARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.
 */

#include "ustring.h"
#include "types.h"
#include "records.h"
#include "formats/coreboot/coreboot_cbfs.h"
#include "formats/uefi/uefi_section.h"
#include "formats/uefi/uefi_file.h"

UString regionTypeToUString(const UINT8 type)
{
    switch (type) {
        // Intel specific
        case Subtypes::DescriptorRegion: return UString("Descriptor");
        case Subtypes::BiosRegion:       return UString("BIOS");
        case Subtypes::MeRegion:         return UString("ME");
        case Subtypes::GbeRegion:        return UString("GbE");
        case Subtypes::PdrRegion:        return UString("PDR");
        case Subtypes::DevExp1Region:    return UString("DevExp1");
        case Subtypes::Bios2Region:      return UString("BIOS2");
        case Subtypes::MicrocodeRegion:  return UString("Microcode");
        case Subtypes::EcRegion:         return UString("EC");
        case Subtypes::DevExp2Region:    return UString("DevExp2");
        case Subtypes::IeRegion:         return UString("IE");
        case Subtypes::Tgbe1Region:      return UString("10GbE1");
        case Subtypes::Tgbe2Region:      return UString("10GbE2");
        case Subtypes::Reserved1Region:  return UString("Reserved1");
        case Subtypes::Reserved2Region:  return UString("Reserved2");
        case Subtypes::PttRegion:        return UString("PTT");
        case Subtypes::OsseRegion:       return UString("OSSE");
        case Subtypes::PaddingRegion:    return UString("Padding");
        case Subtypes::EseRegion:        return UString("ESE");
        case Subtypes::ImdRegion:        return UString("IMD");
    };

    return usprintf("Unknown %02Xh", type);
}

UString itemTypeToUString(const UINT8 type)
{
    switch (type) {
        case Types::Root:                       return UString("Root");
        case Types::Image:                      return UString("Image");
        case Types::Capsule:                    return UString("Capsule");
        case Types::Region:                     return UString("Region");
        case Types::Volume:                     return UString("Volume");
        case Types::Padding:                    return UString("Padding");
        case Types::File:                       return UString("File");
        case Types::Section:                    return UString("Section");
        case Types::FreeSpace:                  return UString("Free space");
        case Types::VssStore:                   return UString("VSS store");
        case Types::Vss2Store:                  return UString("VSS2 store");
        case Types::FtwStore:                   return UString("FTW store");
        case Types::FdcStore:                   return UString("FDC store");
        case Types::SysFStore:                  return UString("SysF store");
        case Types::EvsaStore:                  return UString("EVSA store");
        case Types::CmdbStore:                  return UString("CMDB store");
        case Types::PhoenixFlashMapStore:       return UString("FlashMap store");
        case Types::InsydeFlashDeviceMapStore:  return UString("FlashDeviceMap store");
        case Types::DellDvarStore:              return UString("DVAR store");
        case Types::NvarGuidStore:              return UString("NVAR GUID store");
        case Types::NvarEntry:                  return UString("NVAR entry");
        case Types::VssEntry:                   return UString("VSS entry");
        case Types::SysFEntry:                  return UString("SysF entry");
        case Types::EvsaEntry:                  return UString("EVSA entry");
        case Types::PhoenixFlashMapEntry:       return UString("FlashMap entry");
        case Types::InsydeFlashDeviceMapEntry:  return UString("FlashDeviceMap entry");
        case Types::DellDvarEntry:              return UString("DVAR entry");
        case Types::IntelMicrocode:             return UString("Intel microcode");
        case Types::SlicData:                   return UString("SLIC data");
        case Types::FptStore:                   return UString("FPT store");
        case Types::FptEntry:                   return UString("FPT entry");
        case Types::IfwiHeader:                 return UString("IFWI header");
        case Types::IfwiPartition:              return UString("IFWI partition");
        case Types::FptPartition:               return UString("FPT partition");
        case Types::BpdtStore:                  return UString("BPDT store");
        case Types::BpdtEntry:                  return UString("BPDT entry");
        case Types::BpdtPartition:              return UString("BPDT partition");
        case Types::CpdStore:                   return UString("CPD store");
        case Types::CpdEntry:                   return UString("CPD entry");
        case Types::CpdPartition:               return UString("CPD partition");
        case Types::CpdExtension:               return UString("CPD extension");
        case Types::CpdExtensionEntry:          return UString("CPD extension entry");
        case Types::StartupApDataEntry:         return UString("Startup AP data");
        case Types::DirectoryTable:             return UString("Table");
        case Types::DirectoryTableEntry:        return UString("Table entry");
        case Types::AmdMicrocode:               return UString("AMD microcode");
        case Types::DirectoryRegion:            return UString("Directory region");
        case Types::PspFile:                    return UString("PSP file");
        case Types::AcpiTable:                  return UString("ACPI table");
        case Types::FlashDescriptor:            return UString("Descriptor");
        case Types::ExecutableImage:            return UString("Executable image");
        case Types::MePartition:                return UString("ME partition");
        case Types::IntelAcm:                   return UString("Intel ACM");
        case Types::BootGuardKeyManifest:       return UString("Boot Guard key manifest");
        case Types::BootGuardBootPolicy:        return UString("Boot Guard boot policy");
        case Types::IntelFit:                   return UString("FIT");
        case Types::IntelFitEntry:              return UString("FIT entry");
        case Types::PlatformBootPolicy:         return UString("Platform boot policy");
        case Types::FasrManifest:               return UString("FASR manifest");
        case Types::ControllerFirmware:         return UString("Controller firmware");
        case Types::PfrBlock:                   return UString("PFR block");
        case Types::OptionRom:                  return UString("Option ROM");
        case Types::VideoBiosTable:             return UString("Video BIOS table");
        case Types::Picture:                    return UString("Picture");
        case Types::BootPolicyElement:          return UString("Boot policy element");
        case Types::MeModule:                   return UString("ME module");
        case Types::MeManifestEntry:            return UString("ME manifest entry");
        case Types::PfrBlockEntry:              return UString("PFR block entry");
        case Types::ControllerDirectory:        return UString("Controller directory");
        case Types::ControllerDirectoryEntry:   return UString("Controller directory entry");
        case Types::ControllerManifest:         return UString("Controller manifest");
        case Types::ControllerRangeList:        return UString("Controller range list");
        case Types::ControllerBiosVersion:      return UString("Controller BIOS version");
        case Types::BiosInfoTable:              return UString("BIOS info table");
        case Types::BiosInfoEntry:              return UString("BIOS info entry");
        case Types::EmbeddedControllerFirmware: return UString("Embedded controller firmware");
        case Types::SuperIoFirmware:            return UString("Super I/O firmware");
        case Types::KeyboardControllerFirmware: return UString("Keyboard controller firmware");
        case Types::UsbControllerFirmware:      return UString("USB controller firmware");
        case Types::UsbcControllerFirmware:     return UString("USB-C controller firmware");
        case Types::ChipsetFirmware:            return UString("Chipset firmware");
        case Types::AmiMicrocodeTable:          return UString("Microcode patch description table");
        case Types::AmiFirmwareId:              return UString("AMI firmware ID");
        case Types::BiosId:                     return UString("BIOS ID");
        case Types::DefaultSettings:            return UString("Default settings");
        case Types::SurfaceRegionList:          return UString("Surface region list");
        case Types::SurfaceRegionListEntry:     return UString("Surface region list entry");
        case Types::PowerUnitFirmware:          return UString("Power unit firmware");
        case Types::ImdDirectory:               return UString("IMD directory");
        case Types::ImdRecord:                  return UString("IMD record");
        case Types::AbsoluteAgent:              return UString("Absolute agent");
        case Types::SmbiosTable:                return UString("SMBIOS table");
        case Types::SmbiosStructure:            return UString("SMBIOS structure");
        case Types::AmiDmiStore:                return UString("AMI DMI store");
        case Types::AmiDmiEntry:                return UString("AMI DMI entry");
        case Types::DellWlanFirmware:           return UString("Dell WLAN firmware");
        case Types::AptioCapsuleHeader:         return UString("Aptio capsule header");
        case Types::AmiRomLayout:               return UString("AMI ROM layout");
        case Types::AmiRomLayoutEntry:          return UString("AMI ROM layout entry");
        case Types::InsydeStoredFile:           return UString("Insyde stored file");
        case Types::InsydeSoftwareList:         return UString("Insyde software list");
        case Types::InsydeVersionTable:         return UString("Insyde version table");
        case Types::InsydeDmiStore:             return UString("Insyde DMI store");
        case Types::InsydeDmiEntry:             return UString("Insyde DMI entry");
        case Types::PhoenixFlashDirectory:      return UString("Phoenix flash directory");
        case Types::PhoenixFlashDirectoryEntry: return UString("Phoenix flash directory entry");
        case Types::PhoenixVariableStore:       return UString("Phoenix variable store");
        case Types::PhoenixVariableEntry:       return UString("Phoenix variable entry");
        case Types::PhoenixBlockDirectory:      return UString("Phoenix block directory");
        case Types::PhoenixCmosMap:             return UString("Phoenix CMOS map");
        case Types::PhoenixCmosVariable:        return UString("Phoenix CMOS variable");
        case Types::NsdbStore:                  return UString("NSDB store");
        case Types::NsdbEntry:                  return UString("NSDB entry");
        case Types::PcdDatabase:                return UString("PCD database");
        case Types::FspManifest:                return UString("FSP manifest");
        case Types::FspInfoHeader:              return UString("FSP info header");
        case Types::FspSettings:                return UString("FSP settings");
        case Types::PpamModule:                 return UString("PPAM module");
        case Types::PpamManifest:               return UString("PPAM manifest");
        case Types::AmiSignOn:                  return UString("AMI sign-on");
        case Types::AmiBootGuardSettings:       return UString("AMI Boot Guard settings");
        case Types::ThunderboltFirmware:        return UString("Thunderbolt controller firmware");
        case Types::AmiBiosGuardPackage:        return UString("AMI BIOS Guard package");
        case Types::AmiBiosGuardPackagePart:    return UString("AMI BIOS Guard package part");
        case Types::DellComponent:              return UString("Dell component");
        case Types::VolumeTemplate:             return UString("Volume template");
        case Types::CorebootFlashMap:           return UString("Flash map");
        case Types::CorebootFlashMapArea:       return UString("Flash map area");
        case Types::CbfsFileSystem:             return UString("CBFS");
        case Types::CbfsFile:                   return UString("CBFS file");
        case Types::CbfsPayloadSegment:         return UString("CBFS payload segment");
        case Types::CorebootArchive:            return UString("Coreboot archive");
        case Types::CorebootArchiveFile:        return UString("Coreboot archive file");
        case Types::Sound:                      return UString("Sound");
        case Types::PictureList:                return UString("Picture list");
        case Types::DellVolumeHashTable:        return UString("Dell volume hash table");
        case Types::DellVolumeHashTableEntry:   return UString("Dell volume hash table entry");
        case Types::HpHashTable:                return UString("HP flash hash table");
        case Types::HpHashTableEntry:           return UString("HP flash hash table entry");
        case Types::AmiHashedRomLayout:         return UString("AMI hashed ROM layout");
        case Types::AmiHashedRomLayoutEntry:    return UString("AMI hashed ROM layout entry");
        case Types::LenovoTcpaBlock:            return UString("Lenovo TCPA block");
        case Types::LenovoTcpaRecord:           return UString("Lenovo TCPA record");
        case Types::BiosGuardScript:            return UString("BIOS Guard script");
        case Types::HpHashTableSignature:       return UString("HP flash hash table signature");
        case Types::CseFileSystem:              return UString("CSE file system");
        case Types::CseFile:                    return UString("CSE file");
        case Types::VbootBlock:                 return UString("Verified boot block");
        case Types::VbootGbb:                   return UString("Google binary block");
        case Types::QualcommImage:              return UString("Qualcomm image");
        case Types::ElfHeaders:                 return UString("ELF headers");
        case Types::ElfSegment:                 return UString("ELF segment");
        case Types::QualcommHashSegment:        return UString("Hash segment");
        case Types::CpdVersion:                 return UString("CPD version");
        case Types::SecureBootKeys:             return UString("Secure Boot keys");
        case Types::SignatureList:              return UString("Signature list");
        case Types::Certificate:                return UString("Certificate");
        case Types::PublicKey:                  return UString("Public key");
        case Types::ApcbBlock:                  return UString("APCB");
        case Types::ApcbGroup:                  return UString("APCB group");
        case Types::ApcbEntry:                  return UString("APCB entry");
        case Types::FujitsuFlashMap:            return UString("Fujitsu flash map");
        case Types::FujitsuFlashMapEntry:       return UString("Fujitsu flash map entry");
        case Types::ImageDescriptor:            return UString("Firmware image descriptor");
        case Types::FmpPayload:                 return UString("FMP payload");
        case Types::AsusBackupStore:            return UString("ASUS backup store");
        case Types::DellHashTable:              return UString("Dell hash table");
        case Types::DellHashTableEntry:         return UString("Dell hash table entry");
        case Types::DellEccTable:               return UString("Dell ECC table");
        case Types::DellRecordTable:            return UString("Dell record table");
        case Types::DellSistBlock:              return UString("Dell SIST block");
        case Types::FujitsuPackedData:          return UString("Fujitsu packed data");
        case Types::HpBootBlock:                return UString("HP boot block");
        case Types::HpSignaturePage:            return UString("HP signature page");
        case Types::HpCopyTable:                return UString("HP copy table");
        case Types::HpFlashLog:                 return UString("HP flash log");
        case Types::HpVersionBlock:             return UString("HP version block");
        case Types::HpVolumeBlock:              return UString("HP volume block");
        case Types::HpVolumeSignature:          return UString("HP volume signature");
        case Types::HpBootCopyMark:             return UString("HP boot block copy mark");
        case Types::HpRangeTable:               return UString("HP range table");
        case Types::HpRangeTableEntry:          return UString("HP range table entry");
        case Types::HpRomLayout:                return UString("HP ROM layout");
        case Types::HpRomLayoutEntry:           return UString("HP ROM layout entry");
        case Types::LenvStore:                  return UString("LENV store");
        case Types::LenvEntry:                  return UString("LENV entry");
        case Types::LenovoFlashMap:             return UString("Lenovo flash map");
        case Types::LenovoFlashMapEntry:        return UString("Lenovo flash map entry");
        case Types::LenovoAreaTable:            return UString("Lenovo area table");
        case Types::LenovoAreaTableEntry:       return UString("Lenovo area table entry");
        case Types::LenovoArea:                 return UString("Lenovo area");
        case Types::LenovoVpd:                  return UString("Lenovo VPD");
        case Types::LenovoTpmFirmware:          return UString("Lenovo TPM firmware");
        case Types::SonyPicture:                return UString("Sony picture");
        case Types::DstrPage:                   return UString("DStr page");
        case Types::Var2Store:                  return UString("VAR2 store");
        case Types::Var2Entry:                  return UString("VAR2 entry");
        case Types::GpnvStore:                  return UString("GPNV store");
        case Types::GpnvBlock:                  return UString("GPNV block");
    }

    return usprintf("Unknown %02Xh", type);
}

UString itemSubtypeToUString(const UINT8 type, const UINT8 subtype)
{
    switch (type) {
        case Types::Image:
            if (subtype == Subtypes::IntelImage)
                return UString("Intel");
            if (subtype == Subtypes::UefiImage)
                return UString("UEFI");
            if (subtype == Subtypes::AmdImage)
                return UString("AMD");
            if (subtype == Subtypes::MeUpdateImage)
                return UString("ME");
            break;
        case Types::Padding:
            if (subtype == Subtypes::ZeroPadding)
                return UString("Empty (00h)");
            if (subtype == Subtypes::OnePadding)
                return UString("Empty (FFh)");
            if (subtype == Subtypes::DataPadding)
                return UString("Non-empty");
            break;
        case Types::Volume:
            if (subtype == Subtypes::UnknownVolume)
                return UString("Unknown");
            if (subtype == Subtypes::Ffs2Volume)
                return UString("FFSv2");
            if (subtype == Subtypes::Ffs3Volume)
                return UString("FFSv3");
            if (subtype == Subtypes::NvramVolume)
                return UString("NVRAM");
            if (subtype == Subtypes::AppleMicrocodeVolume)
                return UString("Apple microcode");
            if (subtype == Subtypes::PhoenixVolume)
                return UString("Phoenix");
            break;
        case Types::Capsule:
            if (subtype == Subtypes::AptioSignedCapsule)
                return UString("Aptio signed");
            if (subtype == Subtypes::AptioUnsignedCapsule)
                return UString("Aptio unsigned");
            if (subtype == Subtypes::UefiCapsule)
                return UString("UEFI 2.0");
            if (subtype == Subtypes::ToshibaCapsule)
                return UString("Toshiba");
            break;
        case Types::Region:  return regionTypeToUString(subtype);
        case Types::File:    return fileTypeToUString(subtype);
        case Types::CbfsFile: return cbfsFileSubtypeToUString(subtype);
        case Types::CbfsPayloadSegment:
            if (subtype == Subtypes::CodeCbfsPayloadSegment)
                return UString("Code");
            if (subtype == Subtypes::DataCbfsPayloadSegment)
                return UString("Data");
            if (subtype == Subtypes::UnknownCbfsPayloadSegment)
                return UString("Unknown");
            break;
        case Types::Section: return sectionTypeToUString(subtype);
        case Types::NvarEntry:
            if (subtype == Subtypes::InvalidNvarEntry)
                return UString("Invalid");
            if (subtype == Subtypes::InvalidLinkNvarEntry)
                return UString("Invalid link");
            if (subtype == Subtypes::LinkNvarEntry)
                return UString("Link");
            if (subtype == Subtypes::DataNvarEntry)
                return UString("Data");
            if (subtype == Subtypes::FullNvarEntry)
                return UString("Full");
            break;
        case Types::VssEntry:
            if (subtype == Subtypes::InvalidVssEntry)
                return UString("Invalid");
            if (subtype == Subtypes::StandardVssEntry)
                return UString("Standard");
            if (subtype == Subtypes::AppleVssEntry)
                return UString("Apple");
            if (subtype == Subtypes::AuthVssEntry)
                return UString("Auth");
            if (subtype == Subtypes::IntelVssEntry)
                return UString("Intel");
            break;
        case Types::SysFEntry:
            if (subtype == Subtypes::InvalidSysFEntry)
                return UString("Invalid");
            if (subtype == Subtypes::NormalSysFEntry)
                return UString("Normal");
            break;
        case Types::Var2Entry:
            if (subtype == Subtypes::GroupVar2Entry)
                return UString("Group");
            if (subtype == Subtypes::VariableVar2Entry)
                return UString("Variable");
            break;
        case Types::EvsaEntry:
            if (subtype == Subtypes::InvalidEvsaEntry)
                return UString("Invalid");
            if (subtype == Subtypes::UnknownEvsaEntry)
                return UString("Unknown");
            if (subtype == Subtypes::GuidEvsaEntry)
                return UString("GUID");
            if (subtype == Subtypes::NameEvsaEntry)
                return UString("Name");
            if (subtype == Subtypes::DataEvsaEntry)
                return UString("Data");
            break;
        case Types::PhoenixFlashMapEntry:
            if (subtype == Subtypes::VolumeFlashMapEntry)
                return UString("Volume");
            if (subtype == Subtypes::DataFlashMapEntry)
                return UString("Data");
            if (subtype == Subtypes::UnknownFlashMapEntry)
                return UString("Unknown");
            break;
        case Types::DellDvarEntry:
            if (subtype == Subtypes::InvalidDvarEntry)
                return UString("Invalid");
            if (subtype == Subtypes::NamespaceGuidDvarEntry)
                return UString("Namespace GUID");
            if (subtype == Subtypes::NameIdDvarEntry)
                return UString("Name ID");
            if (subtype == Subtypes::NameStringDvarEntry)
                return UString("Name");
            if (subtype == Subtypes::UnknownDvarEntry)
                return UString("Unknown");
            break;
        case Types::FptEntry:
            if (subtype == Subtypes::ValidFptEntry)
                return UString("Valid");
            if (subtype == Subtypes::InvalidFptEntry)
                return UString("Invalid");
            break;
        case Types::IfwiHeader:
            if (subtype == Subtypes::PrimaryIfwiHeader)
                return UString("Primary");
            if (subtype == Subtypes::BackupIfwiHeader)
                return UString("Backup");
            break;
        case Types::AmiBootGuardSettings:
            if (subtype == Subtypes::PrimaryAmiBootGuardSettings)
                return UString("Primary");
            if (subtype == Subtypes::BackupAmiBootGuardSettings)
                return UString("Backup");
            break;
        case Types::FptStore:
            if (subtype == Subtypes::PrimaryFptStore)
                return UString("Primary");
            if (subtype == Subtypes::BackupFptStore)
                return UString("Backup");
            break;
        case Types::FptPartition:
        case Types::MePartition:
            if (subtype == Subtypes::CodeFptPartition)
                return UString("Code");
            if (subtype == Subtypes::DataFptPartition)
                return UString("Data");
            if (subtype == Subtypes::GlutFptPartition)
                return UString("GLUT");
            if (subtype == Subtypes::NvramFptPartition)
                return UString("NVRAM");
            if (subtype == Subtypes::GenericFptPartition)
                return UString("Generic");
            if (subtype == Subtypes::EffsFptPartition)
                return UString("EFFS");
            if (subtype == Subtypes::UnknownFptPartition)
                return UString("Unknown");
            if (subtype == Subtypes::ZeroFptPartition)
                return UString("Empty (00h)");
            if (subtype == Subtypes::OneFptPartition)
                return UString("Empty (FFh)");
            break;
        case Types::IfwiPartition:
            if (subtype == Subtypes::BootIfwiPartition)
                return UString("Boot");
            if (subtype == Subtypes::DataIfwiPartition)
                return UString("Data");
            break;
        case Types::CpdPartition:
            if (subtype == Subtypes::ManifestCpdPartition)
                return UString("Manifest");
            if (subtype == Subtypes::MetadataCpdPartition)
                return UString("Metadata");
            if (subtype == Subtypes::KeyCpdPartition)
                return UString("Key");
            if (subtype == Subtypes::CodeCpdPartition)
                return UString("Code");
            break;
        case Types::MeModule:
            if (subtype == Subtypes::ManifestMeModule)
                return UString("Manifest");
            if (subtype == Subtypes::ChunkTableMeModule)
                return UString("Chunk table");
            if (subtype == Subtypes::HuffmanDataMeModule)
                return UString("Huffman data");
            if (subtype == Subtypes::CodeMeModule)
                return UString("Code");
            break;
        case Types::MeManifestEntry:
            if (subtype == Subtypes::ModuleMeManifestEntry)
                return UString("Module");
            if (subtype == Subtypes::ExtensionMeManifestEntry)
                return UString("Extension");
            break;
        case Types::IntelAcm:
            if (subtype == Subtypes::TxtAcm)
                return UString("TXT");
            if (subtype == Subtypes::StartupAcm)
                return UString("Startup");
            if (subtype == Subtypes::BootGuardAcm)
                return UString("Boot Guard");
            break;
        case Types::Picture:
            if (subtype == Subtypes::WebpPicture)
                return UString("WebP");
            if (subtype == Subtypes::GifPicture)
                return UString("GIF");
            if (subtype == Subtypes::PcxPicture)
                return UString("PCX");
            if (subtype == Subtypes::TgaPicture)
                return UString("TGA");
            if (subtype == Subtypes::JpegPicture)
                return UString("JPEG");
            if (subtype == Subtypes::BmpPicture)
                return UString("BMP");
            if (subtype == Subtypes::PngPicture)
                return UString("PNG");
            break;
        case Types::HpBootBlock:
            if (subtype == Subtypes::BackupHpBootBlock)
                return UString("Backup");
            if (subtype == Subtypes::SignatureHpBootBlock)
                return UString("Signature");
            break;
        case Types::ControllerFirmware:
        case Types::EmbeddedControllerFirmware:
        case Types::SuperIoFirmware:
        case Types::KeyboardControllerFirmware:
        case Types::UsbControllerFirmware:
        case Types::UsbcControllerFirmware:
        case Types::ThunderboltFirmware:
        case Types::ChipsetFirmware:
        case Types::PowerUnitFirmware:
            switch (subtype) {
                case Subtypes::SmscControllerFirmware:      return UString("SMSC");
                case Subtypes::MicrochipControllerFirmware: return UString("Microchip");
                case Subtypes::IteControllerFirmware:       return UString("ITE");
                case Subtypes::EneControllerFirmware:       return UString("ENE");
                case Subtypes::NuvotonControllerFirmware:   return UString("Nuvoton");
                case Subtypes::AmdControllerFirmware:       return UString("AMD");
                case Subtypes::HuaweiControllerFirmware:    return UString("Huawei/Lenovo");
                case Subtypes::HpControllerFirmware:        return UString("HP");
                case Subtypes::InsydeControllerFirmware:    return UString("Insyde");
                case Subtypes::AsusControllerFirmware:      return UString("ASUS");
                case Subtypes::CypressControllerFirmware:   return UString("Cypress");
                case Subtypes::InfineonControllerFirmware:  return UString("Infineon");
                case Subtypes::TiControllerFirmware:        return UString("TI");
                case Subtypes::ParadeControllerFirmware:    return UString("Parade");
                case Subtypes::IntelControllerFirmware:     return UString("Intel");
                case Subtypes::UnknownControllerFirmware:   return UString("Unknown");
                case Subtypes::ControllerFirmwareLoader:    return UString("Loader");
                case Subtypes::ControllerFirmwareParts:     return UString("Parts");
                case Subtypes::ControllerFirmwarePart:      return UString("Part");
                case Subtypes::ControllerFirmwarePage:      return UString("Page");
            }
            break;
        case Types::StartupApDataEntry:
            if (subtype == Subtypes::x86128kStartupApDataEntry)
                return UString("X86 128K");
            break;
        case Types::DirectoryTable:
            // clang-format off
            if (subtype == Subtypes::PSPDirectory)                 return UString("PSP table");
            if (subtype == Subtypes::ComboDirectory)               return UString("Combo table");
            if (subtype == Subtypes::BIOSDirectory)                return UString("BIOS table");
            if (subtype == Subtypes::ISHDirectory)                 return UString("ISH table");
            if (subtype == Subtypes::FirmwareEntryTable)           return UString("FET");
            // clang-format on
            break;
        case Types::DirectoryTableEntry:
            // clang-format off
            if (subtype == Subtypes::PSPDirectory)                 return UString("PSP directory");
            if (subtype == Subtypes::ComboDirectory)               return UString("Combo directory");
            if (subtype == Subtypes::BIOSDirectory)                return UString("BIOS directory");
            // clang-format on
            break;
        case Types::DirectoryRegion:
            // clang-format off
            if (subtype == Subtypes::PspL1DirectoryRegion)         return UString("PSP");
            if (subtype == Subtypes::PspL2DirectoryRegion)         return UString("PSP L2");
            if (subtype == Subtypes::BiosL1DirectoryRegion)        return UString("BIOS");
            if (subtype == Subtypes::BiosL2DirectoryRegion)        return UString("BIOS L2");
            // clang-format on
            break;
        case Types::PspFile:
            // clang-format off
            if (subtype == Subtypes::PSPDirectory)                 return UString("PSP directory");
            if (subtype == Subtypes::BIOSDirectory)                return UString("BIOS directory");
            if (subtype == Subtypes::AnyDirectory)                 return UString("PSP/BIOS directory");
            if (subtype == Subtypes::UnlistedPspFile)              return UString("Not listed");
            // clang-format on
            break;
        case Types::AcpiTable:
            if (subtype == Subtypes::AmlAcpiTable)
                return UString("AML");
            if (subtype == Subtypes::DataAcpiTable)
                return UString("Data");
            if (subtype == Subtypes::FacsAcpiTable)
                return UString("FACS");
            break;
        case Types::FlashDescriptor:
            if (subtype == Subtypes::MainFlashDescriptor)
                return UString("Main");
            if (subtype == Subtypes::BackupFlashDescriptor)
                return UString("Backup");
            if (subtype == Subtypes::SpareFlashDescriptor)
                return UString("Spare");
            break;
        case Types::PfrBlock:
            if (subtype == Subtypes::UnknownPfrBlock)
                return UString("Unknown");
            if (subtype == Subtypes::PlatformManifestPfrBlock)
                return UString("Platform firmware manifest");
            if (subtype == Subtypes::VolumeManifestPfrBlock)
                return UString("Firmware volume manifest");
            if (subtype == Subtypes::UpdateCapsulePfrBlock)
                return UString("PCH update capsule");
            if (subtype == Subtypes::AttestationManifestPfrBlock)
                return UString("Attestation firmware manifest");
            if (subtype == Subtypes::ControllerCapsulePfrBlock)
                return UString("Controller update capsule");
            if (subtype == Subtypes::BmcManifestPfrBlock)
                return UString("BMC firmware manifest");
            if (subtype == Subtypes::BmcCapsulePfrBlock)
                return UString("BMC update capsule");
            break;
        case Types::PfrBlockEntry:
            if (subtype == Subtypes::DefinitionPfrBlockEntry)
                return UString("Definition");
            if (subtype == Subtypes::MeasurementPfrBlockEntry)
                return UString("Measurement");
            if (subtype == Subtypes::UpdatePagesPfrBlockEntry)
                return UString("Update pages");
            break;
        case Types::ControllerDirectory:
        case Types::ControllerDirectoryEntry:
        case Types::ControllerManifest:
        case Types::ControllerRangeList:
        case Types::ControllerBiosVersion:
            if (subtype == Subtypes::MicrochipControllerTable)
                return UString("Microchip");
            break;
        case Types::BiosInfoEntry:
            switch (subtype) {
                case Subtypes::UnknownBiosInfoEntry:   return UString("Unknown");
                case Subtypes::IbbBiosInfoEntry:       return UString("IBB");
                case Subtypes::PostIbbBiosInfoEntry:   return UString("Post-IBB");
                case Subtypes::NotInFitBiosInfoEntry:  return UString("Not in FIT");
                case Subtypes::MicrocodeBiosInfoEntry: return UString("Microcode");
                case Subtypes::AcmBiosInfoEntry:       return UString("ACM");
                case Subtypes::ManifestBiosInfoEntry:  return UString("Boot Guard manifest");
                case Subtypes::PolicyBiosInfoEntry:    return UString("Policy");
                case Subtypes::UnusedBiosInfoEntry:    return UString("Unused");
            }
            break;
        case Types::FspInfoHeader:
            switch (subtype) {
                case Subtypes::UnknownFspInfoHeader: return UString("Unknown");
                case Subtypes::WholeFspInfoHeader:   return UString("Whole FSP");
                case Subtypes::FspTInfoHeader:       return UString("FSP-T");
                case Subtypes::FspMInfoHeader:       return UString("FSP-M");
                case Subtypes::FspSInfoHeader:       return UString("FSP-S");
                case Subtypes::FspOInfoHeader:       return UString("FSP-O");
            }
            break;
        case Types::FspSettings:
            switch (subtype) {
                case Subtypes::FspTSettings: return UString("FSP-T");
                case Subtypes::FspMSettings: return UString("FSP-M");
                case Subtypes::FspSSettings: return UString("FSP-S");
            }
            break;
        case Types::PpamManifest:
            switch (subtype) {
                case Subtypes::SignedPpamManifest:   return UString("Signed");
                case Subtypes::UnsignedPpamManifest: return UString("Unsigned");
            }
            break;
        case Types::AmiRomLayoutEntry:
        case Types::AmiHashedRomLayoutEntry:
            switch (subtype) {
                case Subtypes::UnknownAmiRomArea: return UString("Unknown");
                case Subtypes::VolumeAmiRomArea:  return UString("Volume");
                case Subtypes::DataAmiRomArea:    return UString("Data");
            }
            break;
        case Types::AmiDmiStore:
            switch (subtype) {
                case Subtypes::FourByteRecordsAmiDmiStore:  return UString("4-byte records");
                case Subtypes::SixByteRecordsAmiDmiStore:   return UString("6-byte records");
                case Subtypes::SevenByteRecordsAmiDmiStore: return UString("7-byte records");
                case Subtypes::NineByteRecordsAmiDmiStore:  return UString("9-byte records");
            }
            break;
        case Types::SlicData:
            if (subtype == Subtypes::PubkeySlicData)
                return UString("Public key");
            if (subtype == Subtypes::MarkerSlicData)
                return UString("Marker");
            break;
        case Types::ExecutableImage:
            if (subtype == Subtypes::Pe32ExecutableImage)
                return UString("PE32");
            if (subtype == Subtypes::TeExecutableImage)
                return UString("TE");
            break;
    }

    return UString();
}

UString itemFileExtension(const UINT8 type, const UINT8 subtype)
{
    if (type == Types::Sound)
        return UString(".wav");
    if (type != Types::Picture)
        return UString();
    switch (subtype) {
        case Subtypes::GifPicture:  return UString(".gif");
        case Subtypes::PcxPicture:  return UString(".pcx");
        case Subtypes::TgaPicture:  return UString(".tga");
        case Subtypes::WebpPicture: return UString(".webp");
        case Subtypes::JpegPicture: return UString(".jpg");
        case Subtypes::BmpPicture:  return UString(".bmp");
        case Subtypes::PngPicture:  return UString(".png");
        default:                    return UString();
    }
}

UString compressionTypeToUString(const UINT8 algorithm)
{
    switch (algorithm) {
        case COMPRESSION_ALGORITHM_NONE:              return UString("None");
        case COMPRESSION_ALGORITHM_EFI11:             return UString("EFI 1.1");
        case COMPRESSION_ALGORITHM_TIANO:             return UString("Tiano");
        case COMPRESSION_ALGORITHM_LZMA:              return UString("LZMA");
        case COMPRESSION_ALGORITHM_LZMA_INTEL_LEGACY: return UString("Intel legacy LZMA");
        case COMPRESSION_ALGORITHM_LZMAF86:           return UString("LZMAF86");
        case COMPRESSION_ALGORITHM_GZIP:              return UString("GZip");
        case COMPRESSION_ALGORITHM_ZLIB:              return UString("Zlib");
        case COMPRESSION_ALGORITHM_BROTLI:            return UString("Brotli");
        case COMPRESSION_ALGORITHM_LZMA_SPLIT_CODE:   return UString("Intel legacy LZMA with split code");
        case COMPRESSION_ALGORITHM_LZ4:               return UString("LZ4");
        case COMPRESSION_ALGORITHM_ZSTD:              return UString("Zstandard");
        case COMPRESSION_ALGORITHM_HUFFMAN:           return UString("Huffman");
        case COMPRESSION_ALGORITHM_XZ:                return UString("XZ");
        case COMPRESSION_ALGORITHM_XOR:               return UString("XOR");
        case COMPRESSION_ALGORITHM_CHUNKS:            return UString("Chunks");
    }

    return usprintf("Unknown %02Xh", algorithm);
}

UString actionTypeToUString(const UINT8 action)
{
    switch (action) {
        case Actions::NoAction: return UString();
        case Actions::Remove:   return UString("Remove");
    }

    return usprintf("Unknown %02Xh", action);
}

UString coverageToUString(const UINT8 coverage, const UINT8 result, const UINT8 kind)
{
    if (coverage == ItemCoverage::None)
        return UString();
    UString text("Covered in full ");
    if (coverage == ItemCoverage::Partial)
        text = UString("Covered in part ");
    if (kind == CoverageKinds::Signature)
        text += UString("by signatures, or by hashes they protect, ");
    else
        text += UString("by hashes that no known signature protects, ");
    if (result == IntegrityResults::Valid)
        return text + UString("valid");
    if (result == IntegrityResults::Invalid)
        return text + UString("at least one invalid");
    return text + UString("at least one not verified");
}

UString integrityMechanismToUString(const UINT8 mechanism)
{
    switch (mechanism) {
        case IntegrityMechanisms::BootGuardIbb:         return UString("Boot Guard IBB hash");
        case IntegrityMechanisms::BootGuardPostIbb:     return UString("Boot Guard post-IBB hash");
        case IntegrityMechanisms::BootGuardObb:         return UString("Boot Guard OBB hash");
        case IntegrityMechanisms::KeyManifestSignature: return UString("Boot Guard key manifest signature");
        case IntegrityMechanisms::BootPolicySignature:  return UString("Boot Guard boot policy signature");
        case IntegrityMechanisms::MicrosoftPmda:        return UString("Microsoft PMDA hash");
        case IntegrityMechanisms::AmiV1:                return UString("AMI v1 protected range hash");
        case IntegrityMechanisms::AmiV2:                return UString("AMI v2 protected range hash");
        case IntegrityMechanisms::AmiV3:                return UString("AMI v3 protected range hash");
        case IntegrityMechanisms::Phoenix:              return UString("Phoenix protected range hash");
        case IntegrityMechanisms::Insyde:               return UString("Insyde flash map hash");
        case IntegrityMechanisms::HpRanges:             return UString("HP signed range table");
        case IntegrityMechanisms::DellRanges:           return UString("Dell protected range hash");
        case IntegrityMechanisms::FspManifestSignature: return UString("FSP manifest signature");
        case IntegrityMechanisms::FspHash:              return UString("FSP hash");
        case IntegrityMechanisms::HpSignature:          return UString("HP signature");
        case IntegrityMechanisms::PfrRanges:            return UString("PFR protected range hash");
        case IntegrityMechanisms::ControllerRanges:     return UString("Controller range signature");
        case IntegrityMechanisms::AcmSignature:         return UString("ACM signature");
        case IntegrityMechanisms::VolumeSignature:      return UString("Volume signature");
        case IntegrityMechanisms::FmpSignature:         return UString("Capsule payload signature");
        case IntegrityMechanisms::MeManifestSignature:  return UString("ME manifest signature");
        case IntegrityMechanisms::AcmXmss:              return UString("ACM XMSS signature");
        case IntegrityMechanisms::MeManifestXmss:       return UString("ME manifest XMSS signature");
        case IntegrityMechanisms::AptioSignature:       return UString("Aptio capsule signature");
        case IntegrityMechanisms::AptioRootSignature:   return UString("Aptio root key signature");
        case IntegrityMechanisms::MeModuleHash:         return UString("ME module hash");
        case IntegrityMechanisms::MePartitionHash:      return UString("ME partition hash");
        case IntegrityMechanisms::HpTableSignature:     return UString("HP range table signature");
        case IntegrityMechanisms::DellSignature:        return UString("Dell signature");
        case IntegrityMechanisms::ControllerHash:       return UString("Controller firmware hash");
        case IntegrityMechanisms::ControllerSignature:  return UString("Controller firmware signature");
        case IntegrityMechanisms::SlicSignature:        return UString("SLIC marker signature");
        case IntegrityMechanisms::FasrSignature:        return UString("FASR manifest signature");
        case IntegrityMechanisms::SectionSignature:     return UString("Section signature");
        case IntegrityMechanisms::DescriptorHash:       return UString("Flash descriptor hash");
        case IntegrityMechanisms::PfrContentHash:       return UString("PFR block hash");
        case IntegrityMechanisms::PfrSignature:         return UString("PFR signature");
        case IntegrityMechanisms::InsydeCapsuleHash:    return UString("Insyde capsule hash");
        case IntegrityMechanisms::CseBootPolicyHash:    return UString("CSE boot policy hash");
        case IntegrityMechanisms::PspSignature:         return UString("PSP file signature");
        case IntegrityMechanisms::PspKeySignature:      return UString("PSP key signature");
        case IntegrityMechanisms::PspBiosSignature:     return UString("PSP BIOS signature");
        case IntegrityMechanisms::CbfsFileHash:         return UString("CBFS file hash");
        case IntegrityMechanisms::DellVolumeHash:       return UString("Dell volume hash");
        case IntegrityMechanisms::BootGuardBsis:        return UString("Boot Guard BSIS hash");
        case IntegrityMechanisms::HpHashTable:          return UString("HP flash range hash");
        case IntegrityMechanisms::AmiHashedRomLayout:   return UString("AMI hashed area");
        case IntegrityMechanisms::LenovoTcpaBlock:      return UString("Lenovo TCPA hash");
        case IntegrityMechanisms::LenovoTcpaSignature:  return UString("Lenovo TCPA signature");
        case IntegrityMechanisms::LenovoObbDigest:      return UString("Lenovo OBB digest");
        case IntegrityMechanisms::InsydeSbbDigest:      return UString("Insyde SBB digest");
        case IntegrityMechanisms::AmiPackageSignature:  return UString("AMI package signature");
        case IntegrityMechanisms::BiosGuardSignature:   return UString("BIOS Guard script signature");
        case IntegrityMechanisms::HpHashTableSignature: return UString("HP flash hash table signature");
        case IntegrityMechanisms::VbootSignature:       return UString("Verified boot signature");
        case IntegrityMechanisms::CbfsHeadersHash:      return UString("CBFS headers hash");
        case IntegrityMechanisms::FlashMapHash:         return UString("Flash map hash");
        case IntegrityMechanisms::QualcommSegmentHash:  return UString("Qualcomm segment hash");
        case IntegrityMechanisms::QualcommSignature:    return UString("Qualcomm image signature");
        case IntegrityMechanisms::FasrVolumeHash:       return UString("FASR volume hash");
    }

    return usprintf("Unknown %02Xh", mechanism);
}

UString integrityResultToUString(const UINT8 result)
{
    switch (result) {
        case IntegrityResults::Valid:   return UString("valid");
        case IntegrityResults::Invalid: return UString("invalid");
        default:                        return UString("not verified");
    }
}

UString hashTypeToUString(const UINT16 algorithm_id)
{
    switch (algorithm_id) {
        case TCG_HASH_ALGORITHM_ID_SHA1:   return UString("SHA1");
        case TCG_HASH_ALGORITHM_ID_SHA256: return UString("SHA256");
        case TCG_HASH_ALGORITHM_ID_SHA384: return UString("SHA384");
        case TCG_HASH_ALGORITHM_ID_SHA512: return UString("SHA512");
        case TCG_HASH_ALGORITHM_ID_NULL:   return UString("NULL");
        case TCG_HASH_ALGORITHM_ID_SM3:    return UString("SM3");
    }

    return usprintf("Unknown %04Xh", algorithm_id);
}

UString tcgAlgorithmToUString(const UINT16 algorithm_id)
{
    switch (algorithm_id) {
        case TCG_SIGNATURE_SCHEME_ID_RSASSA: return UString("RSASSA");
        case TCG_SIGNATURE_SCHEME_ID_RSAPSS: return UString("RSAPSS");
        case TCG_SIGNATURE_SCHEME_ID_ECDSA:  return UString("ECDSA");
        case TCG_SIGNATURE_SCHEME_ID_SM2:    return UString("SM2");
    }

    return hashTypeToUString(algorithm_id);
}
