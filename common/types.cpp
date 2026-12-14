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
#include "ffs.h"
#include "intel_fit.h"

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
        case Types::BootGuardManifest:          return UString("Boot Guard manifest");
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
        case Types::AmiRomLayout:               return UString("AMI ROM layout");
        case Types::AmiRomLayoutEntry:          return UString("AMI ROM layout entry");
        case Types::InsydeBlock:                return UString("Insyde block");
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
        case Types::NsdbStore:                  return UString("NSDB store");
        case Types::NsdbEntry:                  return UString("NSDB entry");
        case Types::FspManifest:                return UString("FSP manifest");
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
        case Types::SonyPicture:                return UString("Sony picture");
    }

    return usprintf("Unknown %02Xh", type);
}

UString itemSubtypeToUString(const UINT8 type, const UINT8 subtype)
{
    switch (type) {
        case Types::Image:
            if (subtype == Subtypes::IntelImage)
                return UString("Intel");
            else if (subtype == Subtypes::UefiImage)
                return UString("UEFI");
            else if (subtype == Subtypes::AmdImage)
                return UString("AMD");
            else if (subtype == Subtypes::MeUpdateImage)
                return UString("ME");
            break;
        case Types::Padding:
            if (subtype == Subtypes::ZeroPadding)
                return UString("Empty (00h)");
            else if (subtype == Subtypes::OnePadding)
                return UString("Empty (FFh)");
            else if (subtype == Subtypes::DataPadding)
                return UString("Non-empty");
            break;
        case Types::Volume:
            if (subtype == Subtypes::UnknownVolume)
                return UString("Unknown");
            else if (subtype == Subtypes::Ffs2Volume)
                return UString("FFSv2");
            else if (subtype == Subtypes::Ffs3Volume)
                return UString("FFSv3");
            else if (subtype == Subtypes::NvramVolume)
                return UString("NVRAM");
            else if (subtype == Subtypes::AppleMicrocodeVolume)
                return UString("Apple microcode");
            else if (subtype == Subtypes::PhoenixVolume)
                return UString("Phoenix");
            break;
        case Types::Capsule:
            if (subtype == Subtypes::AptioSignedCapsule)
                return UString("Aptio signed");
            else if (subtype == Subtypes::AptioUnsignedCapsule)
                return UString("Aptio unsigned");
            else if (subtype == Subtypes::UefiCapsule)
                return UString("UEFI 2.0");
            else if (subtype == Subtypes::ToshibaCapsule)
                return UString("Toshiba");
            break;
        case Types::Region:  return regionTypeToUString(subtype);
        case Types::File:    return fileTypeToUString(subtype);
        case Types::Section: return sectionTypeToUString(subtype);
        case Types::NvarEntry:
            if (subtype == Subtypes::InvalidNvarEntry)
                return UString("Invalid");
            else if (subtype == Subtypes::InvalidLinkNvarEntry)
                return UString("Invalid link");
            else if (subtype == Subtypes::LinkNvarEntry)
                return UString("Link");
            else if (subtype == Subtypes::DataNvarEntry)
                return UString("Data");
            else if (subtype == Subtypes::FullNvarEntry)
                return UString("Full");
            break;
        case Types::VssEntry:
            if (subtype == Subtypes::InvalidVssEntry)
                return UString("Invalid");
            else if (subtype == Subtypes::StandardVssEntry)
                return UString("Standard");
            else if (subtype == Subtypes::AppleVssEntry)
                return UString("Apple");
            else if (subtype == Subtypes::AuthVssEntry)
                return UString("Auth");
            else if (subtype == Subtypes::IntelVssEntry)
                return UString("Intel");
            break;
        case Types::SysFEntry:
            if (subtype == Subtypes::InvalidSysFEntry)
                return UString("Invalid");
            else if (subtype == Subtypes::NormalSysFEntry)
                return UString("Normal");
            break;
        case Types::EvsaEntry:
            if (subtype == Subtypes::InvalidEvsaEntry)
                return UString("Invalid");
            else if (subtype == Subtypes::UnknownEvsaEntry)
                return UString("Unknown");
            else if (subtype == Subtypes::GuidEvsaEntry)
                return UString("GUID");
            else if (subtype == Subtypes::NameEvsaEntry)
                return UString("Name");
            else if (subtype == Subtypes::DataEvsaEntry)
                return UString("Data");
            break;
        case Types::PhoenixFlashMapEntry:
            if (subtype == Subtypes::VolumeFlashMapEntry)
                return UString("Volume");
            else if (subtype == Subtypes::DataFlashMapEntry)
                return UString("Data");
            else if (subtype == Subtypes::UnknownFlashMapEntry)
                return UString("Unknown");
            break;
        case Types::DellDvarEntry:
            if (subtype == Subtypes::InvalidDvarEntry)
                return UString("Invalid");
            else if (subtype == Subtypes::NamespaceGuidDvarEntry)
                return UString("Namespace GUID");
            else if (subtype == Subtypes::NameIdDvarEntry)
                return UString("Name ID");
            else if (subtype == Subtypes::NameStringDvarEntry)
                return UString("Name");
            else if (subtype == Subtypes::UnknownDvarEntry)
                return UString("Unknown");
            break;
        case Types::FptEntry:
            if (subtype == Subtypes::ValidFptEntry)
                return UString("Valid");
            else if (subtype == Subtypes::InvalidFptEntry)
                return UString("Invalid");
            break;
        case Types::FptStore:
            if (subtype == Subtypes::PrimaryFptStore)
                return UString("Primary");
            else if (subtype == Subtypes::BackupFptStore)
                return UString("Backup");
            break;
        case Types::FptPartition:
        case Types::MePartition:
            if (subtype == Subtypes::CodeFptPartition)
                return UString("Code");
            else if (subtype == Subtypes::DataFptPartition)
                return UString("Data");
            else if (subtype == Subtypes::GlutFptPartition)
                return UString("GLUT");
            else if (subtype == Subtypes::NvramFptPartition)
                return UString("NVRAM");
            else if (subtype == Subtypes::GenericFptPartition)
                return UString("Generic");
            else if (subtype == Subtypes::EffsFptPartition)
                return UString("EFFS");
            else if (subtype == Subtypes::UnknownFptPartition)
                return UString("Unknown");
            else if (subtype == Subtypes::ZeroFptPartition)
                return UString("Empty (00h)");
            else if (subtype == Subtypes::OneFptPartition)
                return UString("Empty (FFh)");
            break;
        case Types::IfwiPartition:
            if (subtype == Subtypes::BootIfwiPartition)
                return UString("Boot");
            else if (subtype == Subtypes::DataIfwiPartition)
                return UString("Data");
            break;
        case Types::CpdPartition:
            if (subtype == Subtypes::ManifestCpdPartition)
                return UString("Manifest");
            else if (subtype == Subtypes::MetadataCpdPartition)
                return UString("Metadata");
            else if (subtype == Subtypes::KeyCpdPartition)
                return UString("Key");
            else if (subtype == Subtypes::CodeCpdPartition)
                return UString("Code");
            break;
        case Types::MeModule:
            if (subtype == Subtypes::ManifestMeModule)
                return UString("Manifest");
            else if (subtype == Subtypes::ChunkTableMeModule)
                return UString("Chunk table");
            else if (subtype == Subtypes::HuffmanDataMeModule)
                return UString("Huffman data");
            else if (subtype == Subtypes::CodeMeModule)
                return UString("Code");
            break;
        case Types::MeManifestEntry:
            if (subtype == Subtypes::ModuleMeManifestEntry)
                return UString("Module");
            else if (subtype == Subtypes::ExtensionMeManifestEntry)
                return UString("Extension");
            break;
        case Types::IntelAcm:
            if (subtype == Subtypes::TxtAcm)
                return UString("TXT");
            else if (subtype == Subtypes::StartupAcm)
                return UString("Startup");
            else if (subtype == Subtypes::BootGuardAcm)
                return UString("Boot Guard");
            break;
        case Types::BootGuardManifest:
            if (subtype == Subtypes::KeyManifest)
                return UString("Key manifest");
            else if (subtype == Subtypes::BootPolicy)
                return UString("Boot policy");
            break;
        case Types::Picture:
            if (subtype == Subtypes::JpegPicture)
                return UString("JPEG");
            if (subtype == Subtypes::BmpPicture)
                return UString("BMP");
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
        case Types::ChipsetFirmware:
            switch (subtype) {
                case Subtypes::SmscControllerFirmware:      return UString("SMSC");
                case Subtypes::MicrochipControllerFirmware: return UString("Microchip");
                case Subtypes::IteControllerFirmware:       return UString("ITE");
                case Subtypes::EneControllerFirmware:       return UString("ENE");
                case Subtypes::NuvotonControllerFirmware:   return UString("Nuvoton");
                case Subtypes::AmdControllerFirmware:       return UString("AMD");
                case Subtypes::HuaweiControllerFirmware:    return UString("Huawei");
                case Subtypes::HpControllerFirmware:        return UString("HP");
                case Subtypes::InsydeControllerFirmware:    return UString("Insyde");
                case Subtypes::AsusControllerFirmware:      return UString("ASUS");
                case Subtypes::CypressControllerFirmware:   return UString("Cypress");
                case Subtypes::InfineonControllerFirmware:  return UString("Infineon");
                case Subtypes::TiControllerFirmware:        return UString("TI");
                case Subtypes::ParadeControllerFirmware:    return UString("Parade");
                case Subtypes::UnknownControllerFirmware:   return UString("Unknown");
                case Subtypes::ControllerFirmwareLoader:    return UString("Loader");
                case Subtypes::ControllerFirmwareParts:     return UString("Parts");
                case Subtypes::ControllerFirmwarePart:      return UString("Part");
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
            if (subtype == Subtypes::ImdDirectory)                 return UString("IMD table");
            if (subtype == Subtypes::FitTable)                     return UString("FIT");
            // clang-format on
            break;
        case Types::DirectoryTableEntry:
            // clang-format off
            if (subtype == Subtypes::PSPDirectory)                 return UString("PSP directory");
            if (subtype == Subtypes::ComboDirectory)               return UString("Combo directory");
            if (subtype == Subtypes::BIOSDirectory)                return UString("BIOS directory");
            if (subtype == Subtypes::ImdDirectory)                 return UString("IMD record");
            if (subtype == Subtypes::FitTable)                     return UString("FIT entry");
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
            break;
        case Types::PfrBlockEntry:
            if (subtype == Subtypes::DefinitionPfrBlockEntry)
                return UString("Definition");
            if (subtype == Subtypes::MeasurementPfrBlockEntry)
                return UString("Measurement");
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
        case Types::ExecutableImage:
            if (subtype == Subtypes::Pe32ExecutableImage)
                return UString("PE32");
            if (subtype == Subtypes::TeExecutableImage)
                return UString("TE");
            break;
    }

    return UString();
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
    }

    return usprintf("Unknown %02Xh", algorithm);
}

UString actionTypeToUString(const UINT8 action)
{
    switch (action) {
        case Actions::NoAction: return UString();
        case Actions::Create:   return UString("Create");
        case Actions::Insert:   return UString("Insert");
        case Actions::Replace:  return UString("Replace");
        case Actions::Remove:   return UString("Remove");
        case Actions::Rebuild:  return UString("Rebuild");
        case Actions::Rebase:   return UString("Rebase");
    }

    return usprintf("Unknown %02Xh", action);
}

UString fitEntryTypeToUString(const UINT8 type)
{
    switch (type & 0x7F) {
        case INTEL_FIT_TYPE_HEADER:                     return UString("FIT Header");
        case INTEL_FIT_TYPE_MICROCODE:                  return UString("Microcode");
        case INTEL_FIT_TYPE_STARTUP_AC_MODULE:          return UString("Startup ACM");
        case INTEL_FIT_TYPE_DIAG_AC_MODULE:             return UString("Diagnostic ACM");
        case INTEL_FIT_TYPE_PLATFORM_BOOT_POLICY:       return UString("Platform Boot Policy");
        case INTEL_FIT_TYPE_FIT_RESET_STATE:            return UString("FIT Reset State");
        case INTEL_FIT_TYPE_BIOS_STARTUP_MODULE:        return UString("BIOS Startup Module");
        case INTEL_FIT_TYPE_TPM_POLICY:                 return UString("TPM Policy");
        case INTEL_FIT_TYPE_BIOS_POLICY:                return UString("BIOS Policy");
        case INTEL_FIT_TYPE_TXT_POLICY:                 return UString("TXT Policy");
        case INTEL_FIT_TYPE_BOOT_GUARD_KEY_MANIFEST:    return UString("BootGuard Key Manifest");
        case INTEL_FIT_TYPE_BOOT_GUARD_BOOT_POLICY:     return UString("BootGuard Boot Policy");
        case INTEL_FIT_TYPE_CSE_SECURE_BOOT:            return UString("CSE SecureBoot Settings");
        case INTEL_FIT_TYPE_VAB_PROVISIONING_TABLE:     return UString("VAB Provisioning Table");
        case INTEL_FIT_TYPE_VAB_KEY_MANIFEST:           return UString("VAB Key Manifest");
        case INTEL_FIT_TYPE_VAB_IMAGE_MANIFEST:         return UString("VAB Image Manifest");
        case INTEL_FIT_TYPE_VAB_IMAGE_HASH_DESCRIPTORS: return UString("VAB Image Hash Descriptors");
        case INTEL_FIT_TYPE_SACM_DEBUG_RECORD:          return UString("SACM Debug Record");
        case INTEL_FIT_TYPE_ACM_FEATURE_POLICY:         return UString("ACM Feature Policy");
        case INTEL_FIT_TYPE_SCRTM_ERROR_RECORD:         return UString("SCRTM Error Record");
        case INTEL_FIT_TYPE_JMP_DEBUG_POLICY:           return UString("JMP Debug Policy");
        case INTEL_FIT_TYPE_EMPTY:                      return UString("Empty");
    }

    if (INTEL_FIT_TYPE_IS_OEM(type & 0x7F))
        return usprintf("Platform Manufacturer %02Xh", (type & 0x7F));
    return usprintf("Unknown %02Xh", (type & 0x7F));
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

UString insydeFlashDeviceMapEntryTypeGuidToUString(const EFI_GUID guid)
{
    const UByteArray baGuid(reinterpret_cast<const char*>(&guid), sizeof(EFI_GUID));
    // clang-format off
    if (baGuid == INSYDE_FLASH_MAP_REGION_AUX_FV_GUID)           return UString("Aux Firmware Volume");
    if (baGuid == INSYDE_FLASH_MAP_REGION_BOOT_FV_GUID)          return UString("Boot Firmware Volume");
    if (baGuid == INSYDE_FLASH_MAP_REGION_BVDT_GUID)             return UString("BIOS Version Data Table");
    if (baGuid == INSYDE_FLASH_MAP_REGION_EC_GUID)               return UString("EC Firmware");
    if (baGuid == INSYDE_FLASH_MAP_REGION_FTW_BACKUP_GUID)       return UString("FTW Backup");
    if (baGuid == INSYDE_FLASH_MAP_REGION_FTW_STATE_GUID)        return UString("FTW State");
    if (baGuid == INSYDE_FLASH_MAP_REGION_FV_GUID)               return UString("Firmware Volume");
    if (baGuid == INSYDE_FLASH_MAP_REGION_FV_OTHER_GUID)         return UString("Other Firmware Volume");
    if (baGuid == INSYDE_FLASH_MAP_REGION_GPNV_GUID)             return UString("GPNV");
    if (baGuid == INSYDE_FLASH_MAP_REGION_LICENSE_GUID)          return UString("License");
    if (baGuid == INSYDE_FLASH_MAP_REGION_LOGO_GUID)             return UString("Logo");
    if (baGuid == INSYDE_FLASH_MAP_REGION_FLASH_DEVICE_MAP_GUID) return UString("Flash Device Map");
    if (baGuid == INSYDE_FLASH_MAP_REGION_MICROCODE_GUID)        return UString("Microcode");
    if (baGuid == INSYDE_FLASH_MAP_REGION_MSDM_TABLE_GUID)       return UString("MSDM Table");
    if (baGuid == INSYDE_FLASH_MAP_REGION_MULTI_CONFIG_GUID)     return UString("MultiConfig");
    if (baGuid == INSYDE_FLASH_MAP_REGION_ODM_GUID)              return UString("ODM");
    if (baGuid == INSYDE_FLASH_MAP_REGION_OEM_GUID)              return UString("OEM");
    if (baGuid == INSYDE_FLASH_MAP_REGION_PASSWORD_GUID)         return UString("Password");
    if (baGuid == INSYDE_FLASH_MAP_REGION_SMBIOS_EVENT_LOG_GUID) return UString("SMBIOS Event Log");
    if (baGuid == INSYDE_FLASH_MAP_REGION_SMBIOS_UPDATE_GUID)    return UString("SMBIOS Update");
    if (baGuid == INSYDE_FLASH_MAP_REGION_VAR_GUID)              return UString("Variables");
    if (baGuid == INSYDE_FLASH_MAP_REGION_VAR_DEFAULT_GUID)      return UString("Variable Defaults");
    if (baGuid == INSYDE_FLASH_MAP_REGION_UNKNOWN_GUID)          return UString("Unknown");
    if (baGuid == INSYDE_FLASH_MAP_REGION_UNUSED_GUID)           return UString("Unused");
    if (baGuid == INSYDE_FLASH_MAP_REGION_USB_OPTION_ROM_GUID)   return UString("USB Option ROM");
    if (baGuid == INSYDE_FLASH_MAP_REGION_DXE_FV_GUID)           return UString("DXE Firmware Volume");
    if (baGuid == INSYDE_FLASH_MAP_REGION_PEI_FV_GUID)           return UString("PEI Firmware Volume");
    if (baGuid == INSYDE_FLASH_MAP_REGION_UNSIGNED_FV_GUID)      return UString("Unsigned Firmware Volume");
    if (baGuid == INSYDE_FLASH_MAP_REGION_FACTORY_COPY_GUID)     return UString("Factory Copy");
    if (baGuid == INSYDE_FLASH_MAP_REGION_OPTION_ROM_GUID)       return UString("Option ROM");
    if (baGuid == INSYDE_FLASH_MAP_REGION_BDF_OPTION_ROM_GUID)   return UString("BusDeviceFunction Option ROM");
    if (baGuid == INSYDE_FLASH_MAP_REGION_VERB_TABLE_GUID)       return UString("Verb Table");
    // clang-format on

    // Lenovo-specific
    // clang-format off
    if (baGuid == INSYDE_FLASH_MAP_REGION_LENOVO_VARIABLE1_GUID)           return UString("Lenovo Variable1");
    if (baGuid == INSYDE_FLASH_MAP_REGION_LENOVO_VARIABLE2_GUID)           return UString("Lenovo Variable2");
    if (baGuid == INSYDE_FLASH_MAP_REGION_LENOVO_EEPROM_GUID)              return UString("Lenovo EEPROM");
    if (baGuid == INSYDE_FLASH_MAP_REGION_LENOVO_SUPERVISOR_PASSWORD_GUID) return UString("Lenovo Supervisor Password");
    if (baGuid == INSYDE_FLASH_MAP_REGION_LENOVO_USER_PASSWORD_GUID)       return UString("Lenovo User Password");
    if (baGuid == INSYDE_FLASH_MAP_REGION_LENOVO_SLP20_GUID)               return UString("Lenovo SLP 2.0");
    if (baGuid == INSYDE_FLASH_MAP_REGION_LENOVO_COMPUTRACE_GUID)          return UString("Lenovo Computrace");
    if (baGuid == INSYDE_FLASH_MAP_REGION_LENOVO_CUSTOM_MULTI_LOGO_GUID)   return UString("Lenovo Custom MultiLogo");
    if (baGuid == INSYDE_FLASH_MAP_REGION_LENOVO_RESERVED_GUID)            return UString("Lenovo Reserved");
    if (baGuid == INSYDE_FLASH_MAP_REGION_LENOVO_COMPUTRACE_FV_GUID)       return UString("Lenovo Computrace Volume");
    if (baGuid == INSYDE_FLASH_MAP_REGION_LENOVO_BACKUP_IBB_GUID)          return UString("Lenovo Backup IBB");
    if (baGuid == INSYDE_FLASH_MAP_REGION_LENOVO_VARIABLE_DEBUG_GUID)      return UString("Lenovo Variable Debug");
    if (baGuid == INSYDE_FLASH_MAP_REGION_LENOVO_VARIABLE_SUB1_GUID)       return UString("Lenovo Variable Sub1");
    if (baGuid == INSYDE_FLASH_MAP_REGION_LENOVO_VARIABLE_SUB2_GUID)       return UString("Lenovo Variable Sub2");
    // clang-format on

    return guidToUString(guid);
}
