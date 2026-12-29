/* image_helpers.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The pieces that test images are built from, and searches for what the parser makes of them.
 */

#include "image_helpers.h"

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "../../common/bytereader.h"
#include "../../common/crypto/modular.h"
#include "../../common/crypto/sha2.h"
#include "../../common/databases.h"
#include "../../common/der.h"
#include "../../common/ffsparser.h"
#include "../../common/formats/amd/amd_efs.h"
#include "../../common/formats/amd/amd_image.h"
#include "../../common/formats/amd/amd_psp_directory.h"
#include "../../common/formats/amd/amd_psp_file.h"
#include "../../common/formats/ami/ami_microcode_table.h"
#include "../../common/formats/controllers/controller_firmware.h"
#include "../../common/formats/controllers/smsc_firmware.h"
#include "../../common/formats/controllers/ti_firmware.h"
#include "../../common/formats/dell/dell_hash_table.h"
#include "../../common/formats/hp/hp_boot_block.h"
#include "../../common/formats/hp/hp_controller_firmware.h"
#include "../../common/formats/intel/intel_acm.h"
#include "../../common/formats/intel/intel_boot_guard.h"
#include "../../common/formats/intel/intel_boot_policy.h"
#include "../../common/formats/intel/intel_bpdt.h"
#include "../../common/formats/intel/intel_cpd.h"
#include "../../common/formats/intel/intel_cse_extension.h"
#include "../../common/formats/intel/intel_fit.h"
#include "../../common/formats/intel/intel_flash_descriptor.h"
#include "../../common/formats/intel/intel_fpt.h"
#include "../../common/formats/intel/intel_ifwi.h"
#include "../../common/formats/intel/intel_imd.h"
#include "../../common/formats/intel/intel_key_manifest.h"
#include "../../common/formats/intel/intel_key_signature.h"
#include "../../common/formats/intel/intel_me_code.h"
#include "../../common/formats/intel/intel_me_manifest.h"
#include "../../common/formats/intel/intel_microcode.h"
#include "../../common/formats/intel/intel_pfr.h"
#include "../../common/formats/intel/intel_pfr_update.h"
#include "../../common/formats/intel/intel_vbt.h"
#include "../../common/formats/uefi/uefi_acpi.h"
#include "../../common/formats/uefi/uefi_capsule.h"
#include "../../common/formats/uefi/uefi_file.h"
#include "../../common/formats/uefi/uefi_nsdb.h"
#include "../../common/formats/uefi/uefi_option_rom.h"
#include "../../common/formats/uefi/uefi_pe.h"
#include "../../common/formats/uefi/uefi_section.h"
#include "../../common/formats/uefi/uefi_volume.h"
#include "../../common/formats/uefi/uefi_vss.h"
#include "../../common/nvramparser.h"
#include "../../common/parsercontext.h"
#include "../../common/parserinvariants.h"
#include "../../common/rawarea.h"
#include "../../common/resolver.h"
#include "../../common/third-party/LZMA/LzmaCompress.h"
#include "../../common/third-party/brotli/include/brotli/encode.h"
#include "../../common/third-party/zlib/zlib.h"
#include "../../common/types.h"
#include "../../common/utility.h"
#include "unit_tests.h"

void put(std::string & bytes, const size_t offset, const UINT64 value, const size_t size)
{
    for (size_t i = 0; i < size; i++)
        bytes[offset + i] = (char)(UINT8)(value >> (8 * i));
}

UByteArray toBytes(const std::string & bytes)
{
    return UByteArray(bytes.data(), (int)bytes.size());
}

std::string ffsSection(const UINT8 type, const std::string & body)
{
    std::string section(sizeof(EFI_COMMON_SECTION_HEADER), '\0');
    put(section, offsetof(EFI_COMMON_SECTION_HEADER, Size), section.size() + body.size(),
        sizeof(EFI_COMMON_SECTION_HEADER::Size));
    section[offsetof(EFI_COMMON_SECTION_HEADER, Type)] = (char)type;
    return section + body;
}

std::string crc32Section(const std::string & section)
{
    const std::string guid(EFI_GUIDED_SECTION_CRC32.constData(), 16);
    const std::string offsetAndAttributes("\x1C\x00\x02\x00", 4);
    std::string checksum(4, '\0');
    put(checksum, 0, crc32(0, reinterpret_cast<const UINT8*>(section.data()), (uInt)section.size()), 4);
    return ffsSection(EFI_SECTION_GUID_DEFINED, guid + offsetAndAttributes + checksum + section);
}

std::string ffsFileWithGuid(const std::string & guid, const UINT8 type, const std::string & body,
                            const UINT8 attributes)
{
    std::string header(sizeof(EFI_FFS_FILE_HEADER), '\0');
    header.replace(0, 16, guid.substr(0, 16));
    header[offsetof(EFI_FFS_FILE_HEADER, Type)] = (char)type;
    header[offsetof(EFI_FFS_FILE_HEADER, Attributes)] = (char)attributes;
    put(header, offsetof(EFI_FFS_FILE_HEADER, Size), header.size() + body.size(),
        sizeof(EFI_FFS_FILE_HEADER::Size));
    UINT8 sum = 0;
    for (size_t i = 0; i < header.size(); i++)
        sum = (UINT8)(sum + (UINT8)header[i]);
    header[offsetof(EFI_FFS_FILE_HEADER, IntegrityCheck.Checksum.Header)] = (char)(0x100 - sum);
    header[offsetof(EFI_FFS_FILE_HEADER, IntegrityCheck.Checksum.File)] = (char)FFS_FIXED_CHECKSUM2;
    // Erase polarity 1 inverts the bits of the state
    header[offsetof(EFI_FFS_FILE_HEADER, State)] =
        (char)~(EFI_FILE_HEADER_CONSTRUCTION | EFI_FILE_HEADER_VALID | EFI_FILE_DATA_VALID);
    return header + body;
}

std::string ffsFile(const UINT8 guidByte, const UINT8 type, const std::string & body, const UINT8 attributes)
{
    return ffsFileWithGuid(std::string(16, (char)guidByte), type, body, attributes);
}

// The volumes here have a block map of one entry, and the entry of zeros that ends it
static const size_t VOLUME_HEADER_SIZE = sizeof(EFI_FIRMWARE_VOLUME_HEADER) + 2 * sizeof(EFI_FV_BLOCK_MAP_ENTRY);
// Their attributes: every defined bit below the alignment, erase polarity 1 among them, and an alignment of 16
static const UINT32 VOLUME_ATTRIBUTES = 0x0004FEFF;

std::string ffsVolume(const std::vector<std::string> & files, const size_t volumeSize)
{
    std::string body;
    for (size_t i = 0; i < files.size(); i++)
        body += files[i] + std::string((8 - files[i].size() % 8) % 8, '\xFF');
    const size_t size = volumeSize ? volumeSize : (VOLUME_HEADER_SIZE + body.size() + 0x40 + 0xFF) & ~(size_t)0xFF;

    std::string header(VOLUME_HEADER_SIZE, '\0');
    const UINT8 ffs2Guid[16] = { 0x78, 0xE5, 0x8C, 0x8C, 0x3D, 0x8A, 0x1C, 0x4F,
                                 0x99, 0x35, 0x89, 0x61, 0x85, 0xC3, 0x2D, 0xD3 };
    for (size_t i = 0; i < 16; i++)
        header[offsetof(EFI_FIRMWARE_VOLUME_HEADER, FileSystemGuid) + i] = (char)ffs2Guid[i];
    put(header, offsetof(EFI_FIRMWARE_VOLUME_HEADER, FvLength), size, 8);
    header.replace(offsetof(EFI_FIRMWARE_VOLUME_HEADER, Signature), 4, "_FVH");
    put(header, offsetof(EFI_FIRMWARE_VOLUME_HEADER, Attributes), VOLUME_ATTRIBUTES, 4);
    put(header, offsetof(EFI_FIRMWARE_VOLUME_HEADER, HeaderLength), VOLUME_HEADER_SIZE, 2);
    header[offsetof(EFI_FIRMWARE_VOLUME_HEADER, Revision)] = 2;
    // One block of the size of the volume
    const size_t blockMap = sizeof(EFI_FIRMWARE_VOLUME_HEADER);
    put(header, blockMap + offsetof(EFI_FV_BLOCK_MAP_ENTRY, NumBlocks), 1, 4);
    put(header, blockMap + offsetof(EFI_FV_BLOCK_MAP_ENTRY, Length), size, 4);
    UINT16 sum = 0;
    for (size_t i = 0; i < header.size(); i += 2)
        sum = (UINT16)(sum + (UINT8)header[i] + ((UINT8)header[i + 1] << 8));
    put(header, offsetof(EFI_FIRMWARE_VOLUME_HEADER, Checksum), (UINT16)(0x10000 - sum), 2);
    return header + body + std::string(size - VOLUME_HEADER_SIZE - body.size(), '\xFF');
}

std::string volumeWithDataAt100h(const std::string & guid, const std::string & data)
{
    std::string volume = ffsVolume(std::vector<std::string>(), 0x2000);
    volume.replace(offsetof(EFI_FIRMWARE_VOLUME_HEADER, FileSystemGuid), 16, guid);
    put(volume, offsetof(EFI_FIRMWARE_VOLUME_HEADER, Checksum), 0, 2);
    UINT16 sum = 0;
    for (size_t i = 0; i < VOLUME_HEADER_SIZE; i += 2)
        sum = (UINT16)(sum + (UINT8)volume[i] + ((UINT8)volume[i + 1] << 8));
    put(volume, offsetof(EFI_FIRMWARE_VOLUME_HEADER, Checksum), (UINT16)(0x10000 - sum), 2);
    volume.replace(0x100, data.size(), data);
    return volume;
}

std::string nvramVolume(const std::string & store)
{
    return volumeWithDataAt100h(std::string(NVRAM_MAIN_STORE_VOLUME_GUID.constData(), 16), store);
}

void sumVolumeHeader(std::string & volume, const size_t headerSize)
{
    put(volume, offsetof(EFI_FIRMWARE_VOLUME_HEADER, Checksum), 0, 2);
    UINT16 sum = 0;
    for (size_t i = 0; i < headerSize; i += 2)
        sum = (UINT16)(sum + (UINT8)volume[i] + ((UINT8)volume[i + 1] << 8));
    put(volume, offsetof(EFI_FIRMWARE_VOLUME_HEADER, Checksum), (UINT16)(0x10000 - sum), 2);
}

void stateErasePolarity0(std::string & volume)
{
    put(volume, offsetof(EFI_FIRMWARE_VOLUME_HEADER, Attributes), 0, 4);
    put(volume, offsetof(EFI_FIRMWARE_VOLUME_HEADER, Checksum), 0, 2);
    UINT16 sum = 0;
    for (size_t i = 0; i < VOLUME_HEADER_SIZE; i += 2)
        sum = (UINT16)(sum + (UINT8)volume[i] + ((UINT8)volume[i + 1] << 8));
    put(volume, offsetof(EFI_FIRMWARE_VOLUME_HEADER, Checksum), (UINT16)(0x10000 - sum), 2);
}

std::string vss2Variable(const std::string & name, const std::string & data)
{
    std::string variable("\xAA\x55\x3F\0\7\0\0\0", 8);
    variable.resize(offsetof(VSS_AUTH_VARIABLE_HEADER, VendorGuid), '\0');
    variable += std::string(16, '\x21');
    put(variable, offsetof(VSS_AUTH_VARIABLE_HEADER, NameSize), 2 * name.size() + 2, 4);
    put(variable, offsetof(VSS_AUTH_VARIABLE_HEADER, DataSize), data.size(), 4);
    for (size_t i = 0; i < name.size(); i++)
        variable += std::string(1, name[i]) + '\0';
    return variable + std::string(2, '\0') + data;
}

UINT32 topAddress(const size_t size, const size_t offset)
{
    return (UINT32)(0x100000000ULL - size + offset);
}

// A FIT entry's size takes the low 3 bytes of its field, and the entries here are of version 1.0, as most are
static const size_t FIT_ENTRY_SIZE_BYTES = 3;
static const UINT16 FIT_ENTRY_VERSION = 0x0100;

std::string fitTable(const std::vector<std::pair<UINT64, UINT8>> & entries, const UINT32 size)
{
    std::string fit(16 * (entries.size() + 1), '\0');
    fit.replace(0, 8, "_FIT_   ");
    put(fit, offsetof(INTEL_FIT_ENTRY, Size), entries.size() + 1, FIT_ENTRY_SIZE_BYTES);
    put(fit, offsetof(INTEL_FIT_ENTRY, Version), INTEL_FIT_HEADER_VERSION, 2);
    for (size_t i = 0; i < entries.size(); i++) {
        put(fit, 16 * (i + 1), entries[i].first, 8);
        put(fit, 16 * (i + 1) + offsetof(INTEL_FIT_ENTRY, Size), size, FIT_ENTRY_SIZE_BYTES);
        put(fit, 16 * (i + 1) + offsetof(INTEL_FIT_ENTRY, Version), FIT_ENTRY_VERSION, 2);
        fit[16 * (i + 1) + offsetof(INTEL_FIT_ENTRY, Type)] = (char)entries[i].second;
    }
    return fit;
}

// The pad file that fills a volume up to its volume top file has a GUID of FFh bytes
static const UINT8 PAD_FILE_GUID_BYTE = 0xFF;

std::string topVolume(const std::vector<std::string> & files, const UINT32 fitAddress, const size_t size)
{
    // The volume top file takes the last 100h bytes of the volume
    std::string vtfBody(0x100 - sizeof(EFI_FFS_FILE_HEADER), '\0');
    put(vtfBody, vtfBody.size() - INTEL_FIT_POINTER_OFFSET, fitAddress, 4);
    const UINT8 vtfGuid[16] = { 0x2E, 0x06, 0xA0, 0x1B, 0x79, 0xC7, 0x82, 0x45,
                                0x85, 0x66, 0x33, 0x6A, 0xE8, 0xF7, 0x8F, 0x09 };
    const std::string vtf = ffsFileWithGuid(std::string(reinterpret_cast<const char*>(vtfGuid), 16),
                                            EFI_FV_FILETYPE_SECURITY_CORE, vtfBody);
    std::vector<std::string> all;
    size_t used = VOLUME_HEADER_SIZE;
    for (size_t i = 0; i < files.size(); i++) {
        all.push_back(files[i]);
        used += ALIGN8(files[i].size());
    }
    const std::string padding(size - used - sizeof(EFI_FFS_FILE_HEADER) - vtf.size(), '\xFF');
    all.push_back(ffsFile(PAD_FILE_GUID_BYTE, EFI_FV_FILETYPE_PAD, padding));
    all.push_back(vtf);
    return ffsVolume(all, size);
}

std::vector<UINT16> region(const UINT16 number, const UINT16 first, const UINT16 last)
{
    std::vector<UINT16> entry;
    entry.push_back(number);
    entry.push_back(first);
    entry.push_back(last);
    return entry;
}

// The descriptors here put their component section at 30h, their region section at 40h and their master section
// at 80h
static const UINT32 DESCRIPTOR_COMPONENT_SECTION = 0x30;
static const UINT32 DESCRIPTOR_REGION_SECTION = 0x40;
static const UINT32 DESCRIPTOR_MASTER_SECTION = 0x80;
// Flash parameters with a read clock frequency other than 0, which marks a descriptor of version 2
static const UINT32 DESCRIPTOR_V2_FLASH_PARAMETERS = 0x00020000;
// A base above the limit, which is 0, leaves a region unused
static const UINT16 DESCRIPTOR_UNUSED_REGION_BASE = 0x7FFF;
// In version 2, the bits of each master let it read regions 0 to 7 and write none
static const UINT32 DESCRIPTOR_MASTER_ACCESS = 0xFFFF;

std::string intelDescriptor(const std::vector<std::vector<UINT16>> & regions)
{
    std::string descriptor(0x1000, '\xFF');
    put(descriptor, 0x10, FLASH_DESCRIPTOR_SIGNATURE, 4);
    // The map follows the header, and keeps bits 11:4 of the offsets of the sections
    const size_t map = sizeof(FLASH_DESCRIPTOR_HEADER);
    put(descriptor, map + offsetof(FLASH_DESCRIPTOR_MAP, ComponentBase),
        (DESCRIPTOR_COMPONENT_SECTION >> 4) | ((DESCRIPTOR_REGION_SECTION >> 4) << 16), 4);
    put(descriptor, map + offsetof(FLASH_DESCRIPTOR_MAP, MasterBase), DESCRIPTOR_MASTER_SECTION >> 4, 4);
    put(descriptor, map + offsetof(FLASH_DESCRIPTOR_MAP, ProcStrapsBase), 0, 4);
    put(descriptor, DESCRIPTOR_COMPONENT_SECTION, DESCRIPTOR_V2_FLASH_PARAMETERS, 4);
    for (size_t k = 0; k < 16; k++) {
        put(descriptor, DESCRIPTOR_REGION_SECTION + 4 * k, DESCRIPTOR_UNUSED_REGION_BASE, 2);
        put(descriptor, DESCRIPTOR_REGION_SECTION + 4 * k + 2, 0, 2);
    }
    for (size_t i = 0; i < regions.size(); i++) {
        put(descriptor, DESCRIPTOR_REGION_SECTION + 4 * regions[i][0], regions[i][1], 2);
        put(descriptor, DESCRIPTOR_REGION_SECTION + 4 * regions[i][0] + 2, regions[i][2], 2);
    }
    for (size_t k = 0; k < 4; k++)
        put(descriptor, DESCRIPTOR_MASTER_SECTION + 4 * k, DESCRIPTOR_MASTER_ACCESS, 4);
    return descriptor;
}

// The BIOS region of the image below takes its 4 KB blocks 2 to this one
static const UINT16 INTEL_IMAGE_BIOS_LAST_BLOCK = 3;

std::string intelImage(const bool reserved)
{
    std::vector<std::vector<UINT16>> regions;
    regions.push_back(region(Subtypes::DescriptorRegion, 0, 0));
    regions.push_back(region(Subtypes::MeRegion, 1, 1));
    regions.push_back(region(Subtypes::BiosRegion, 2, INTEL_IMAGE_BIOS_LAST_BLOCK));
    if (reserved)
        regions.push_back(region(Subtypes::Reserved1Region, 4, 4));
    std::string image = intelDescriptor(regions);
    image += std::string(0x1000, '\x5A');
    image += ffsVolume(std::vector<std::string>(), 0x2000);
    if (reserved)
        image += std::string(0x1000, '\x5A');
    return image;
}

std::string pfrBlock(const UINT32 type, const std::string & content)
{
    PFR_BLOCK_HEADER header = { };
    header.Signature = PFR_BLOCK_SIGNATURE;
    header.ContentSize = (UINT32)content.size();
    header.ContentType = type;
    sha384(content.data(), (unsigned long)content.size(), header.Sha384);
    std::string block = std::string(reinterpret_cast<const char*>(&header), sizeof(header));
    block.resize(PFR_BLOCK_CONTENT_OFFSET, '\0');
    put(block, PFR_BLOCK_KEYS_OFFSET, PFR_BLOCK_KEYS_SIGNATURE, sizeof(UINT32));
    return block + content;
}

std::string pfrUpdatePages(const std::string & flash, const std::string & pages)
{
    std::string changed(pages.size() / 8, '\0');
    std::string stored(pages.size() / 8, '\0');
    std::string data;
    for (size_t i = 0; i < pages.size(); i++) {
        const char bit = (char)(0x80 >> i % 8);
        if (pages[i] == 'w' || pages[i] == 'e')
            changed[i / 8] |= bit;
        if (pages[i] == 'w') {
            stored[i / 8] |= bit;
            data += padTo(flash.substr(i * 0x1000, 0x1000), 0x1000, '\xFF');
        }
    }
    PFR_UPDATE_HEADER header = { };
    header.Signature = PFR_UPDATE_SIGNATURE;
    header.Version = 2;
    header.PageSize = PFR_UPDATE_PAGE_SIZE;
    header.PatternSize = 1;
    header.Pattern = ERASED_BYTE;
    header.PageCount = (UINT32)pages.size();
    header.DataSize = (UINT32)data.size();
    return std::string(reinterpret_cast<const char*>(&header), sizeof(header)) + changed + stored + data;
}

UByteArray imageWithControllerFirmware(const std::string & area)
{
    return toBytes(area
                   + std::string((0x1000 - area.size() % 0x1000) % 0x1000, '\xFF')
                   + ffsVolume(std::vector<std::string>(), 0x1000));
}

UByteArray volumeEndingWith(const std::string & block, const UINT32 blankSize)
{
    std::string volume = ffsVolume(std::vector<std::string>(), 0x2000);
    volume.replace(volume.size() - block.size() - blankSize, block.size(), block);
    return toBytes(volume);
}

std::string padTo(std::string data, const size_t size, const char fill)
{
    data.resize(size, fill);
    return data;
}

std::string bytesOfHex(const char* hex)
{
    std::string bytes;
    for (size_t i = 0; hex[i] && hex[i + 1]; i += 2) {
        const char pair[3] = { hex[i], hex[i + 1], '\0' };
        bytes += (char)strtoul(pair, NULL, 16);
    }
    return bytes;
}

const char* manifestKeyModulus =
    "B9D12BAED86EB5608D750CBE5D60A22A0F3D07D04F6FD19A3AD1012F4B483860A4980637FDA4F5DCE0B14757F814819A"
    "BCA4FEEDA0D90E7C322B783553F276AB80DD3C7CD246838E2B987D76A45A6EA12D960684D8E41E2EFB36D21280473404"
    "1D28FD69A50A3DF37FB85EC360436CD4DDFC42A4A8FFF475159E23275B61E73FB8468204FCCDFEC9A4B11AF3A2FB4154"
    "116E7BB2DA8B18C4D8F161597943A60AE44C18A0BEE68E7BFC7D8E25AF8D87DADC3BEF1E35CEFF991E5907795B933ABF"
    "DD67FDC1971090265A200DAE29210CF3523FDD21AFBBC3FDFA37CF0C9D36EDD40E763A2933ED0203E21DE7E5CFA1414E"
    "CB56962A733A29EABC056B2A0367FF6B";

const char* ecdsaTestKey = "11A40665B6796E72B6D8098492861109DEEAD00C60F18AFF7CDECEEC07BAA5B8"
                           "D517E562332D88B19AE6F309430EA9F73CE920BABDB13C03891E2AFF6E08FF2E";

std::string pe32Section(const UINT32 imageBase, const UINT16 characteristics, const UINT32 relocationsSize)
{
    const size_t peOffset = 0x40;
    const size_t fileHeader = peOffset + 4;
    const size_t optionalHeader = fileHeader + sizeof(EFI_IMAGE_FILE_HEADER);
    std::string pe(optionalHeader + sizeof(EFI_IMAGE_OPTIONAL_HEADER32), '\0');
    put(pe, 0, EFI_IMAGE_DOS_SIGNATURE, 2);
    put(pe, offsetof(EFI_IMAGE_DOS_HEADER, e_lfanew), peOffset, 4);
    put(pe, peOffset, EFI_IMAGE_PE_SIGNATURE, 4);
    put(pe, fileHeader + offsetof(EFI_IMAGE_FILE_HEADER, Machine), EFI_IMAGE_FILE_MACHINE_I386, 2);
    put(pe, fileHeader + offsetof(EFI_IMAGE_FILE_HEADER, SizeOfOptionalHeader),
        sizeof(EFI_IMAGE_OPTIONAL_HEADER32), 2);
    put(pe, fileHeader + offsetof(EFI_IMAGE_FILE_HEADER, Characteristics), characteristics, 2);
    put(pe, optionalHeader + offsetof(EFI_IMAGE_OPTIONAL_HEADER32, Magic), EFI_IMAGE_PE_OPTIONAL_HDR32_MAGIC, 2);
    put(pe, optionalHeader + offsetof(EFI_IMAGE_OPTIONAL_HEADER32, ImageBase), imageBase, 4);
    put(pe, optionalHeader + offsetof(EFI_IMAGE_OPTIONAL_HEADER32, NumberOfRvaAndSizes),
        EFI_IMAGE_NUMBER_OF_DIRECTORY_ENTRIES, 4);
    put(pe,
        optionalHeader
            + offsetof(EFI_IMAGE_OPTIONAL_HEADER32, DataDirectory)
            + EFI_IMAGE_DIRECTORY_ENTRY_BASERELOC * sizeof(EFI_IMAGE_DATA_DIRECTORY)
            + 4,
        relocationsSize, 4);
    return ffsSection(EFI_SECTION_PE32, pe + std::string(16, '\xC3'));
}

std::string peWithSection(const std::string & data)
{
    std::string pe =
        pe32Section(0, EFI_IMAGE_FILE_EXECUTABLE_IMAGE | EFI_IMAGE_FILE_32BIT_MACHINE, 0x10).substr(4) + data;
    const size_t fileHeader = 0x44;
    const size_t sectionTable = fileHeader + sizeof(EFI_IMAGE_FILE_HEADER) + sizeof(EFI_IMAGE_OPTIONAL_HEADER32);
    std::string section(sizeof(EFI_IMAGE_SECTION_HEADER), '\0');
    put(section, offsetof(EFI_IMAGE_SECTION_HEADER, SizeOfRawData), pe.size() - sectionTable, 4);
    put(section, offsetof(EFI_IMAGE_SECTION_HEADER, PointerToRawData), sectionTable + section.size(), 4);
    put(pe, fileHeader + offsetof(EFI_IMAGE_FILE_HEADER, NumberOfSections), 1, 2);
    pe.insert(sectionTable, section);
    return pe;
}

std::string teSection(const UINT64 imageBase, const UINT16 strippedSize, const UINT32 relocationsSize,
                      const UINT32 relocationsAddress)
{
    std::string te(sizeof(EFI_IMAGE_TE_HEADER), '\0');
    put(te, offsetof(EFI_IMAGE_TE_HEADER, Signature), EFI_IMAGE_TE_SIGNATURE, 2);
    put(te, offsetof(EFI_IMAGE_TE_HEADER, Machine), EFI_IMAGE_FILE_MACHINE_I386, 2);
    put(te, offsetof(EFI_IMAGE_TE_HEADER, StrippedSize), strippedSize, 2);
    put(te, offsetof(EFI_IMAGE_TE_HEADER, ImageBase), imageBase, 8);
    put(te, offsetof(EFI_IMAGE_TE_HEADER, DataDirectory), relocationsAddress, 4);
    put(te, offsetof(EFI_IMAGE_TE_HEADER, DataDirectory) + 4, relocationsSize, 4);
    return ffsSection(EFI_SECTION_TE, te + std::string(16, '\xC3'));
}

std::string teWithSection(const std::string & data)
{
    const UINT16 strippedSize = 0x200;
    const size_t sectionTable = sizeof(EFI_IMAGE_TE_HEADER);
    std::string te = teSection(0, strippedSize, 0).substr(sizeof(EFI_COMMON_SECTION_HEADER)) + data;
    std::string section(sizeof(EFI_IMAGE_SECTION_HEADER), '\0');
    put(section, offsetof(EFI_IMAGE_SECTION_HEADER, SizeOfRawData), te.size() - sectionTable, 4);
    // The offsets count the bytes that were stripped, but not the header that is there instead
    put(section, offsetof(EFI_IMAGE_SECTION_HEADER, PointerToRawData), strippedSize + section.size(), 4);
    put(te, offsetof(EFI_IMAGE_TE_HEADER, NumberOfSections), 1, 1);
    put(te, offsetof(EFI_IMAGE_TE_HEADER, Subsystem), EFI_IMAGE_SUBSYSTEM_EFI_BOOT_SERVICE_DRIVER, 1);
    te.insert(sectionTable, section);
    return te;
}

std::string volumeWithRawData(const std::string & data, const bool isFile)
{
    const UINT8 guidByte = 0x41;
    std::string file = ffsFile(guidByte, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, data));
    if (isFile)
        file = ffsFile(guidByte, EFI_FV_FILETYPE_RAW, data);
    return ffsVolume({ file }, 0x1000);
}

// The data of the GUIDed sections here follows their headers
static const size_t GUIDED_SECTION_DATA_OFFSET =
    sizeof(EFI_COMMON_SECTION_HEADER) + sizeof(EFI_GUID_DEFINED_SECTION);

std::string lzmaSection(const std::string & compressed)
{
    std::string header(sizeof(EFI_GUID_DEFINED_SECTION), '\0');
    header.replace(0, 16, std::string(EFI_GUIDED_SECTION_LZMA.constData(), 16));
    put(header, offsetof(EFI_GUID_DEFINED_SECTION, DataOffset), GUIDED_SECTION_DATA_OFFSET, 2);
    put(header, offsetof(EFI_GUID_DEFINED_SECTION, Attributes), EFI_GUIDED_SECTION_PROCESSING_REQUIRED, 2);
    return ffsSection(EFI_SECTION_GUID_DEFINED, header + compressed);
}

std::string lzmaSectionOf(const std::string & data)
{
    std::vector<UINT8> stream(data.size() * 2 + 0x100);
    UINT32 size = (UINT32)stream.size();
    REQUIRE(LzmaCompress(reinterpret_cast<const UINT8*>(data.data()), (UINT32)data.size(), stream.data(), &size,
                         0x800000)
            == U_SUCCESS);
    return lzmaSection(std::string(reinterpret_cast<const char*>(stream.data()), size));
}

std::string compressedSection(const UByteArray & stream, const UINT32 unpackedSize)
{
    std::string header(sizeof(EFI_COMPRESSION_SECTION), '\0');
    put(header, offsetof(EFI_COMPRESSION_SECTION, UncompressedLength), unpackedSize, 4);
    put(header, offsetof(EFI_COMPRESSION_SECTION, CompressionType), EFI_STANDARD_COMPRESSION, 1);
    return ffsSection(EFI_SECTION_COMPRESSION, header + std::string(stream.constData(), (size_t)stream.size()));
}

std::string compressedFixedFile()
{
    static const char bytes[] =
        "\x5D\x00\x00\x01\x00\x04\x10\x00\x00\x00\x00\x00\x00\x00\x02\x04\x82\x22\xAB\x62\x64\xBE\x4D\xE3"
        "\xA4\x08\x8D\xF8\x22\xA1\xEC\x72\xA7\x63\xD8\x85\xF1\xB3\xAC\xA9\x3D\xB2\xF8\xB6\xA7\x4A\x16\xA0"
        "\x68\x1F\xDC\x2C\xFE\x20\x85\xDF\xD7\x08\xEC\x1B\x19\x4A\xE6\xC1\x0C\xE0\xAD\x9C\xF2\xC1\x9C\xCC"
        "\x45\x23\xA7\xCE\xA4\x58\x9D\x26\x37\x10\x01\x6A\x2F\x56\xC3\x24\xE9\xA0\x47\x8E\x44\xF1\x14\x2B"
        "\xBC\xAF\xD9\x27\x0D\xDE\xFF\xFB\x04\xE4\x00";
    return std::string(bytes, sizeof(bytes) - 1);
}

// Both sums of Fletcher-32 start at FFFFh, and fold their carries back in at least every 359 words, before
// they can overflow 32 bits
static const UINT32 FLETCHER32_START = 0xFFFF;
static const size_t FLETCHER32_BLOCK_WORDS = 359;

UINT32 fletcher32(const std::string & bytes)
{
    UINT32 c0 = FLETCHER32_START;
    UINT32 c1 = FLETCHER32_START;
    const size_t words = bytes.size() / 2;
    for (size_t start = 0; start < words; start += FLETCHER32_BLOCK_WORDS) {
        for (size_t w = start; w < words && w < start + FLETCHER32_BLOCK_WORDS; w++) {
            c0 += (UINT8)bytes[2 * w] | ((UINT32)(UINT8)bytes[2 * w + 1] << 8);
            c1 += c0;
        }
        c0 = (UINT16)c0 + (c0 >> 16);
        c1 = (UINT16)c1 + (c1 >> 16);
    }
    c0 = (UINT16)c0 + (c0 >> 16);
    c1 = (UINT16)c1 + (c1 >> 16);
    return (c1 << 16) | c0;
}

std::string amdDirectory(const UINT32 cookie, const std::vector<std::string> & entries,
                         const UINT32 additionalInfo)
{
    std::string table(sizeof(AMD_PSPBIOS_COMMON_HEADER), '\0');
    put(table, offsetof(AMD_PSPBIOS_COMMON_HEADER, Cookie), cookie, 4);
    put(table, offsetof(AMD_PSPBIOS_COMMON_HEADER, NumEntries), entries.size(), 4);
    put(table, offsetof(AMD_PSPBIOS_COMMON_HEADER, AdditionalInfo), additionalInfo, 4);
    for (size_t i = 0; i < entries.size(); i++)
        table += entries[i];
    // The checksum covers all behind it
    const size_t checked = offsetof(AMD_PSPBIOS_COMMON_HEADER, NumEntries);
    put(table, offsetof(AMD_PSPBIOS_COMMON_HEADER, Checksum), fletcher32(table.substr(checked)), 4);
    return table;
}

std::string pspEntry(const UINT8 type, const UINT32 size, const UINT64 address)
{
    std::string entry(16, '\0');
    entry[0] = (char)type;
    put(entry, 4, size, 4);
    put(entry, 8, address, 8);
    return entry;
}

std::string uefiCapsule(const std::string & guid, const UINT32 flags, const std::string & image)
{
    std::string header(sizeof(EFI_CAPSULE_HEADER), '\0');
    header.replace(offsetof(EFI_CAPSULE_HEADER, CapsuleGuid), sizeof(EFI_GUID), guid);
    put(header, offsetof(EFI_CAPSULE_HEADER, HeaderSize), sizeof(EFI_CAPSULE_HEADER), 4);
    put(header, offsetof(EFI_CAPSULE_HEADER, Flags), flags, 4);
    put(header, offsetof(EFI_CAPSULE_HEADER, CapsuleImageSize), sizeof(EFI_CAPSULE_HEADER) + image.size(), 4);
    return header + image;
}

std::string hpBootBlock(const std::string & marker, const std::string & content, const size_t size)
{
    std::string block = marker;
    block.resize(0x10, '\x05');
    put(block, offsetof(HP_BOOT_BLOCK_HEADER, Size), size, 4);
    block += std::string(0x100, '\x5A') + content;
    block.resize(size, '\xFF');
    return block;
}

// The Dell hash tables here are of version 13, and keep their page ECC table at 5D0h
static const UINT32 DELL_HASH_TABLE_VERSION = 13;
static const UINT32 DELL_HASH_TABLE_ECC_OFFSET = 0x5D0;

std::string dellHashTable(const std::string & records)
{
    std::string table("ECCMBIST", 8);
    table.resize(DELL_HASH_TABLE_HEADER_SIZE, '\0');
    put(table, offsetof(DELL_HASH_TABLE_HEADER, Version), DELL_HASH_TABLE_VERSION, 4);
    put(table, offsetof(DELL_HASH_TABLE_HEADER, Size), DELL_PAGE_SIZE, 4);
    put(table, offsetof(DELL_HASH_TABLE_HEADER, HeaderSize), DELL_HASH_TABLE_HEADER_SIZE, 4);
    put(table, offsetof(DELL_HASH_TABLE_HEADER, EccOffset), DELL_HASH_TABLE_ECC_OFFSET, 4);
    table += records;
    return std::string(DELL_SIGNATURE_SIZE, '\xA5') + table + std::string(DELL_PAGE_SIZE - table.size(), '\0');
}

std::string dellVolume(const std::vector<std::pair<UINT32, std::string>> & blocks)
{
    std::string volume = ffsVolume(std::vector<std::string>(), 0x4000);
    for (size_t i = 0; i < blocks.size(); i++)
        volume.replace(blocks[i].first, blocks[i].second.size(), blocks[i].second);
    return volume;
}

std::string optionRom(const UINT8 baseClass)
{
    // A PCI data structure of 18h bytes for an image of two blocks, the last one
    static const char pcir[] = "PCIR\x86\x80\x02\x01\0\0\x18\0\0\0\0\0\x02\0\0\0\0\x80\0\0";
    const size_t pcirOffset = 0x40;
    std::string rom(0x400, '\x11');
    put(rom, 0, PCI_EXPANSION_ROM_SIGNATURE, 2);
    rom[2] = (char)(rom.size() / PCI_EXPANSION_ROM_BLOCK_SIZE);
    put(rom, PCI_EXPANSION_ROM_PCIR_OFFSET, pcirOffset, 2);
    rom.replace(pcirOffset, sizeof(pcir) - 1, std::string(pcir, sizeof(pcir) - 1));
    rom[pcirOffset + offsetof(PCI_DATA_STRUCTURE, BaseClass)] = (char)baseClass;
    UINT8 sum = 0;
    for (size_t i = 0; i < rom.size(); i++)
        sum = (UINT8)(sum + (UINT8)rom[i]);
    rom[rom.size() - 1] = (char)(rom[rom.size() - 1] - sum);
    return rom;
}

void putChecksum8(std::string & data, const size_t offset)
{
    UINT8 sum = 0;
    for (size_t i = 0; i < data.size(); i++)
        sum = (UINT8)(sum + (UINT8)data[i]);
    data[offset] = (char)(UINT8)((UINT8)data[offset] - sum);
}

std::string videoBiosTable()
{
    // The header of the data, then the first of its blocks: its ID and size
    static const char start[] = "BIOS_DATA_BLOCK \x8E\0\x16\0\0\0\xFE\x40\0";
    std::string data = std::string(start, sizeof(start) - 1)
        + "1654Intel PCI Accelerated SVGA BIOS\r\nBuild Number: 1654 PC 14.34  06/12/2008\r\n";
    data.resize(0x100, '\0');
    put(data, offsetof(VIDEO_BIOS_TABLE_DATA, Size), data.size(), 2);
    std::string table("$VBT CANTIGA        \x64\0\x30\0\0\0\0\0\x30\0\0\0", 32);
    table.resize(sizeof(VIDEO_BIOS_TABLE_HEADER), '\0');
    table += data;
    put(table, offsetof(VIDEO_BIOS_TABLE_HEADER, TableSize), table.size(), 2);
    putChecksum8(table, offsetof(VIDEO_BIOS_TABLE_HEADER, Checksum));
    return table;
}

std::string videoBiosTableBlock()
{
    VIDEO_BIOS_TABLE_BLOCK_HEADER header = { };
    header.Signature = VIDEO_BIOS_TABLE_BLOCK_SIGNATURE;
    strcpy(header.Name, VIDEO_BIOS_TABLE_BLOCK_NAME);
    std::string block = std::string(reinterpret_cast<const char*>(&header), sizeof(header)) + videoBiosTable();
    block.resize(VIDEO_BIOS_TABLE_BLOCK_SIZE, '\0');
    block.back() = '\x12'; // Behind the table, where the checksum counts it too
    putChecksum8(block, sizeof(header) + offsetof(VIDEO_BIOS_TABLE_HEADER, Checksum));
    return block;
}

std::string jpegPicture()
{
    // The start of the image and a JFIF header, the frame header, the scan header, and the scan, with a stuffed
    // FFh byte and a restart marker in it, up to the end of the image
    static const char bytes[] = "\xFF\xD8\xFF\xE0\x00\x10JFIF\0\x01\x01\0\0\x01\0\x01\0\0"
                                "\xFF\xC0\x00\x0B\x08\x00\xC8\x01\x2C\x01\x01\x11\0"
                                "\xFF\xDA\x00\x08\x01\x01\0\0\x3F\0"
                                "code\xFF\0code\xFF\xD0"
                                "code\xFF\xD9";
    return std::string(bytes, sizeof(bytes) - 1);
}

std::string nsdbRecord(const UINT64 skuId, const UINT16 defaultId, const std::string & data)
{
    std::string record(sizeof(NSDB_RECORD_HEADER), '\0');
    put(record, offsetof(NSDB_RECORD_HEADER, DataSize), record.size() + data.size(), 4);
    put(record, offsetof(NSDB_RECORD_HEADER, HeaderSize), NSDB_RECORD_HEADER_SIZE, 1);
    put(record, offsetof(NSDB_RECORD_HEADER, SkuId), skuId, 8);
    put(record, offsetof(NSDB_RECORD_HEADER, DefaultId), defaultId, 2);
    record += data;
    return record + std::string((8 - record.size() % 8) % 8, '\0');
}

std::string nsdbStore(const std::string & records)
{
    std::string header("NSDB");
    header.resize(sizeof(NSDB_STORE_HEADER), '\0');
    put(header, offsetof(NSDB_STORE_HEADER, Length), header.size() + records.size(), 4);
    put(header, offsetof(NSDB_STORE_HEADER, MaxLength), header.size() + records.size(), 4);
    return header + records;
}

std::string nsdbSettings(const std::string & name)
{
    std::string wideName;
    for (size_t i = 0; i < name.size(); i++)
        wideName += std::string(1, name[i]) + std::string(1, '\0');
    wideName += std::string(2, '\0');
    const std::string data = "12345";
    std::string variable(sizeof(VSS_VARIABLE_HEADER), '\0');
    put(variable, offsetof(VSS_VARIABLE_HEADER, StartId), NVRAM_VSS_VARIABLE_START_ID, 2);
    put(variable, offsetof(VSS_VARIABLE_HEADER, State), NVRAM_VSS_VARIABLE_ADDED, 1);
    const UINT32 attributes = NVRAM_VSS_VARIABLE_NON_VOLATILE
        | NVRAM_VSS_VARIABLE_BOOTSERVICE_ACCESS
        | NVRAM_VSS_VARIABLE_RUNTIME_ACCESS;
    put(variable, offsetof(VSS_VARIABLE_HEADER, Attributes), attributes, 4);
    put(variable, offsetof(VSS_VARIABLE_HEADER, NameSize), wideName.size(), 4);
    put(variable, offsetof(VSS_VARIABLE_HEADER, DataSize), data.size(), 4);
    variable.replace(offsetof(VSS_VARIABLE_HEADER, VendorGuid), 16, std::string(16, 'V'));
    variable += wideName + data;
    variable += std::string((4 - variable.size() % 4) % 4, '\0');
    std::string store(NVRAM_FDC_STORE_GUID.constData(), 16);
    store.resize(sizeof(VSS2_VARIABLE_STORE_HEADER), '\0');
    store += variable;
    put(store, offsetof(VSS2_VARIABLE_STORE_HEADER, Size), store.size(), 4);
    store[offsetof(VSS2_VARIABLE_STORE_HEADER, Format)] = (char)NVRAM_VSS_VARIABLE_STORE_FORMATTED;
    store[offsetof(VSS2_VARIABLE_STORE_HEADER, State)] = (char)NVRAM_VSS_VARIABLE_STORE_HEALTHY;
    return store;
}

UByteArray nsdbImage(const std::string & body)
{
    return toBytes(ffsVolume(std::vector<std::string>(1, ffsFile('Q', EFI_FV_FILETYPE_RAW, body))));
}

size_t pinCount(const TreeModel & model, const UModelIndex & index, const UINT8 reason, const UINT8 detail)
{
    size_t count = 0;
    const std::vector<PIN_RECORD> pins = pinsOf(model, index);
    for (size_t i = 0; i < pins.size(); i++) {
        if (pins[i].reason == reason && pins[i].detail == detail)
            count++;
    }
    return count;
}

// The AMD images here keep their PSP directory and their BIOS directory in the 4 KB blocks behind the embedded
// firmware structure
static const UINT32 PSP_DIRECTORY_OFFSET = 0x21000;
static const UINT32 BIOS_DIRECTORY_OFFSET = 0x22000;

void placeAmdDirectories(std::string & image, const std::vector<std::string> & biosEntries,
                         const UINT32 biosDirectoryInfo)
{
    const UINT32 imageAddress = 0xFFFC0000;
    const std::string pspDirectory = amdDirectory(AMD_PSP_DIRECTORY_HEADER_SIGNATURE, std::vector<std::string>());
    const std::string biosDirectory = amdDirectory(AMD_BIOS_HEADER_SIGNATURE, biosEntries, biosDirectoryInfo);
    image.replace(PSP_DIRECTORY_OFFSET, pspDirectory.size(), pspDirectory);
    image.replace(BIOS_DIRECTORY_OFFSET, biosDirectory.size(), biosDirectory);
    const UINT32 efs = AMD_EMBEDDED_FIRMWARE_OFFSET;
    put(image, efs, AMD_EMBEDDED_FIRMWARE_SIGNATURE, 4);
    put(image, efs + offsetof(AMD_EMBEDDED_FIRMWARE, PSP_Directory), imageAddress + PSP_DIRECTORY_OFFSET, 4);
    put(image, efs + offsetof(AMD_EMBEDDED_FIRMWARE, BIOS1_Entry), imageAddress + BIOS_DIRECTORY_OFFSET, 4);
}

std::string amdImageWithPspEntries(const std::vector<std::string> & entries, const UINT32 pspDirectoryInfo)
{
    std::string image(0x40000, '\xFF');
    placeAmdDirectories(image, std::vector<std::string>());
    const std::string directory = amdDirectory(AMD_PSP_DIRECTORY_HEADER_SIGNATURE, entries, pspDirectoryInfo);
    image.replace(PSP_DIRECTORY_OFFSET, directory.size(), directory);
    return image;
}

std::string bootPartition(const std::vector<std::string> & names)
{
    std::string file(0x1000, '\xFF');
    const size_t tableSize = sizeof(CPD_REV2_HEADER) + sizeof(CPD_ENTRY) * names.size();
    file.replace(0, tableSize, std::string(tableSize, '\0'));
    file.replace(0x00, 4, "$CPD");
    put(file, offsetof(CPD_REV2_HEADER, NumEntries), names.size(), 4);
    put(file, offsetof(CPD_REV2_HEADER, HeaderVersion), CPD_HEADER_VERSION_2, 1);
    put(file, offsetof(CPD_REV2_HEADER, EntryVersion), 1, 1);
    put(file, offsetof(CPD_REV2_HEADER, HeaderLength), sizeof(CPD_REV2_HEADER), 1);
    file.replace(offsetof(CPD_REV2_HEADER, ShortName), 4, "IBBP");
    for (size_t i = 0; i < names.size(); i++) {
        const size_t entry = sizeof(CPD_REV2_HEADER) + sizeof(CPD_ENTRY) * i;
        file.replace(entry, names[i].size(), names[i]);
        put(file, entry + offsetof(CPD_ENTRY, Offset), 0x1000 + 0x4000 * i, 4);
        put(file, entry + offsetof(CPD_ENTRY, Length), 0x4000, 4);
        file += topVolume(std::vector<std::string>(), 0, 0x4000);
    }
    return file;
}

std::string splitBootPartition(const std::string & data, const UINT32 flags)
{
    std::string partition(0x1000, '\xFF');
    const size_t entry = sizeof(BPDT_HEADER);
    partition.replace(0, entry + sizeof(BPDT_ENTRY), std::string(entry + sizeof(BPDT_ENTRY), '\0'));
    put(partition, offsetof(BPDT_HEADER, Signature), BPDT_GREEN_SIGNATURE, 4);
    put(partition, offsetof(BPDT_HEADER, NumEntries), 1, 2);
    put(partition, offsetof(BPDT_HEADER, HeaderVersion), BPDT_HEADER_VERSION_1, 1);
    put(partition, entry + offsetof(BPDT_ENTRY, Type), BPDT_ENTRY_TYPE_OBBP | flags << 16, 4);
    put(partition, entry + offsetof(BPDT_ENTRY, Offset), 0x1000, 4);
    put(partition, entry + offsetof(BPDT_ENTRY, Size), data.size(), 4);
    return partition + data;
}

std::string hpLayoutEntry(const UINT32 type, const UINT32 address, const UINT32 size)
{
    std::string entry(16, '\0');
    put(entry, 0, type, 4);
    put(entry, 4, address, 4);
    put(entry, 8, size, 4);
    return entry;
}

std::string hpLayoutFile(const std::string & entries, const char* signature)
{
    const char guid[] = "\xA7\x5D\xC4\xA2\x68\xD0\xF7\x48\x89\x16\x8D\x05\x73\xE7\xD8\x50";
    return ffsFileWithGuid(std::string(guid, 16), EFI_FV_FILETYPE_RAW, std::string(signature, 16) + entries);
}

// HP keeps a copy of both AMD directories in the 8 KB at 24000h, which its layout file in a volume at 30000h lists
static const UINT32 HP_PSP_DIRECTORY_COPY = 0x24000;
static const UINT32 HP_BIOS_DIRECTORY_COPY = 0x25000;
static const UINT32 HP_LAYOUT_VOLUME_OFFSET = 0x30000;

std::string amdImageWithHpCopy(const UINT32 copySize)
{
    std::string bytes(0x40000, '\xFF');
    placeAmdDirectories(bytes, std::vector<std::string>());
    bytes.replace(HP_PSP_DIRECTORY_COPY, 0x1000, bytes.substr(PSP_DIRECTORY_OFFSET, 0x1000));
    bytes.replace(HP_BIOS_DIRECTORY_COPY, 0x1000, bytes.substr(BIOS_DIRECTORY_OFFSET, 0x1000));
    const std::string entries = hpLayoutEntry(0x05, 0xFFFE1000, 0x2000)
        + hpLayoutEntry(0x12, 0xFFFE4000, copySize)
        + std::string(16, '\0');
    const std::string volume = ffsVolume(std::vector<std::string>(1, hpLayoutFile(entries)));
    bytes.replace(HP_LAYOUT_VOLUME_OFFSET, volume.size(), volume);
    return bytes;
}

UModelIndex directoryTableAt(const TreeModel & model, const UINT32 base)
{
    const UModelIndex found = model.findByBase(base);
    if (found.isValid() && model.base(found) == base && model.type(found) == Types::DirectoryTable)
        return found;
    return UModelIndex();
}

const char* hpControllerSignature =
    "295C601A4F0F3259EB9618B69C74CF7B93F516CFE5E06D80D16EBFF4CEF4D65AE37A1D4882CACC6DA80BF28A8A469B6D"
    "56CE515F6603606640691D21740E67E759FD5BCF2964DCBB85EB29D28F7906FDC495ED4D6821D050165BBA9F3DBCB348"
    "946E9000E612B3AB62704DF1DA6089A9AA9EBA99036EA4F8964AFB3D9B0CEDA4015164E8724738026F414436B82E8396"
    "ED15DBCE31D1F8CEE279866ECFF5F17C20B17F25DF75E9AF09C12F7454FE83B08F8A824AE27BD16545AD2D0E009C8D6C"
    "46983CF7A9BCFA6773783DCF5CC66C873B878D2AD5BC8D66CD44F7D4CBF40D160C45B5CF0211497BE04D4AB51C87233D"
    "836F39542B7F8AD7218437346BDB52A1";

// A type of HP's signed blocks: a 2048-bit key at 8, its signature at 208h, the load table at 308h and the code
// at 330h
static const UINT32 HP_BLOCK_TYPE = 0x01F14444;
static const size_t HP_BLOCK_SIGNATURE_OFFSET = 0x208;
static const size_t HP_BLOCK_TABLE_OFFSET = 0x308;
static const size_t HP_BLOCK_CODE_OFFSET = 0x330;
// The version, load address and entry point of the block here, which the parser only shows, and the size of
// its small block
static const UINT32 HP_BLOCK_TABLE_VERSION = 0x00041329;
static const UINT32 HP_BLOCK_LOAD_ADDRESS = 0x10040000;
static const UINT32 HP_BLOCK_ENTRY_POINT = 0x10040010;
static const UINT32 HP_BLOCK_SMALL_BLOCK_SIZE = 0x1C;

std::string hpControllerFirmware()
{
    const std::string modulus = bytesOfHex(manifestKeyModulus);
    const std::string signature = bytesOfHex(hpControllerSignature);
    std::string header(HP_BLOCK_CODE_OFFSET, '\0');
    put(header, 0, HP_CONTROLLER_SIGNATURE, 4);
    put(header, 4, HP_BLOCK_TYPE, 4);
    header.replace(0x8, modulus.size(), std::string(modulus.rbegin(), modulus.rend()));
    header.replace(HP_BLOCK_SIGNATURE_OFFSET, signature.size(), std::string(signature.rbegin(), signature.rend()));
    const size_t table = HP_BLOCK_TABLE_OFFSET;
    put(header, table + offsetof(HP_CONTROLLER_LOAD_TABLE, Version), HP_BLOCK_TABLE_VERSION, 4);
    put(header, table + offsetof(HP_CONTROLLER_LOAD_TABLE, LoadAddress), HP_BLOCK_LOAD_ADDRESS, 4);
    put(header, table + offsetof(HP_CONTROLLER_LOAD_TABLE, EntryPoint), HP_BLOCK_ENTRY_POINT, 4);
    put(header, table + offsetof(HP_CONTROLLER_LOAD_TABLE, CodeSize), 0x100, 4);
    put(header, table + offsetof(HP_CONTROLLER_LOAD_TABLE, SmallBlockSize), HP_BLOCK_SMALL_BLOCK_SIZE, 4);
    put(header, table + offsetof(HP_CONTROLLER_LOAD_TABLE, DataSize), 0x20, 4);
    return header
        + std::string(0x100, '\x3C')
        + std::string(HP_BLOCK_SMALL_BLOCK_SIZE, '\x5A')
        + std::string(0x20, '\xC3');
}

const char smscControllerSignature[] =
    "063BADCDDC157EEE47146AF04B624BA0C6FC802B36E9E0E204ECA055E0B154A506F7DAD61FC5AEA03FFBFF1D573269DD"
    "8AD5704618BFA4145F1963E5BD298CC76883542A8BA18F252FCA3B14EF7632D619589877B40798AB3583D54EF06D5F01"
    "8D2F2188DE08EB4081A7FBFB2A2D8F20A856A7E0E54AF0E9F8208D92ABE4768F327E7F1C9540265DBADBBEC26649504D"
    "BE45109B973AFC3EA8180E047C6CF4E8D1F95AFC1F75BD128D7D99C9499D637269AC2E2321A3CEDBA1C96DBBBA242E8A"
    "D710DE50AD0FFD49DDDE91908602056638886A867A7343D8E89A446A8AC6937DEDFC9D684F1A22C7CC0CFB032E89803C"
    "A24196245998D2C67CD8A3A8A59884CF";

// Flags and an entry point of SMSC firmware, which the parser only shows
static const UINT32 SMSC_FLAGS = 0x020300;
static const UINT32 SMSC_ENTRY_POINT = 0x00100164;

std::string smscControllerFirmware()
{
    const std::string modulus = bytesOfHex(manifestKeyModulus);
    const std::string signature = bytesOfHex(smscControllerSignature);
    std::string header(sizeof(SMSC_FIRMWARE_HEADER), '\0');
    put(header, offsetof(SMSC_FIRMWARE_HEADER, Signature), SMSC_FIRMWARE_SIGNATURE, 4);
    put(header, offsetof(SMSC_FIRMWARE_HEADER, Flags), SMSC_FLAGS, sizeof(SMSC_FIRMWARE_HEADER::Flags));
    put(header, offsetof(SMSC_FIRMWARE_HEADER, LoadAddress), 0x00100000, 4);
    put(header, offsetof(SMSC_FIRMWARE_HEADER, EntryPoint), SMSC_ENTRY_POINT, 4);
    put(header, offsetof(SMSC_FIRMWARE_HEADER, CodeBlocks), 2, 2);
    put(header, offsetof(SMSC_FIRMWARE_HEADER, CodeOffset), header.size(), 4);
    put(header, offsetof(SMSC_FIRMWARE_HEADER, Exponent), CONTROLLER_RSA_EXPONENT, 4);
    header.replace(offsetof(SMSC_FIRMWARE_HEADER, Modulus), modulus.size(),
                   std::string(modulus.rbegin(), modulus.rend()));
    return header + std::string(0x80, '\x3C') + std::string(signature.rbegin(), signature.rend());
}

std::string zlibSection(const std::string & payload)
{
    uLongf streamSize = compressBound((uLong)payload.size());
    std::string stream(streamSize, '\0');
    if (compress2(reinterpret_cast<Bytef*>(&stream[0]), &streamSize,
                  reinterpret_cast<const Bytef*>(payload.data()), (uLong)payload.size(), Z_BEST_COMPRESSION)
        != Z_OK)
        return std::string();
    stream.resize(streamSize);
    std::string header(sizeof(EFI_GUID_DEFINED_SECTION), '\0');
    header.replace(0, 16, std::string(EFI_GUIDED_SECTION_ZLIB_AMD.constData(), 16));
    put(header, offsetof(EFI_GUID_DEFINED_SECTION, DataOffset), GUIDED_SECTION_DATA_OFFSET, 2);
    put(header, offsetof(EFI_GUID_DEFINED_SECTION, Attributes), EFI_GUIDED_SECTION_PROCESSING_REQUIRED, 2);
    std::string amdHeader(EFI_AMD_ZLIB_HEADER_SIZE, '\0');
    put(amdHeader, offsetof(EFI_AMD_ZLIB_SECTION_HEADER, CompressedSize), stream.size(), 4);
    return ffsSection(EFI_SECTION_GUID_DEFINED, header + amdHeader + stream);
}

std::string brotliSection(const std::string & stream, const size_t unpackedSize, const UINT64 memory)
{
    const size_t brotli = sizeof(EFI_GUID_DEFINED_SECTION);
    std::string header(brotli + sizeof(EFI_BROTLI_SECTION_HEADER), '\0');
    header.replace(0, 16, std::string(EFI_GUIDED_SECTION_BROTLI.constData(), 16));
    put(header, offsetof(EFI_GUID_DEFINED_SECTION, DataOffset), GUIDED_SECTION_DATA_OFFSET, 2);
    put(header, offsetof(EFI_GUID_DEFINED_SECTION, Attributes), EFI_GUIDED_SECTION_PROCESSING_REQUIRED, 2);
    put(header, brotli + offsetof(EFI_BROTLI_SECTION_HEADER, DecompressedSize), unpackedSize, 8);
    put(header, brotli + offsetof(EFI_BROTLI_SECTION_HEADER, ScratchBufferSize), memory, 8);
    return ffsSection(EFI_SECTION_GUID_DEFINED, header + stream);
}

std::string brotliStream(const std::string & data, const int quality)
{
    std::vector<uint8_t> stream(BrotliEncoderMaxCompressedSize(data.size()));
    size_t size = stream.size();
    const uint8_t* const bytes = reinterpret_cast<const uint8_t*>(data.data());
    REQUIRE(BrotliEncoderCompress(quality, 18, BROTLI_MODE_GENERIC, data.size(), bytes, &size, stream.data())
            == BROTLI_TRUE);
    return std::string(reinterpret_cast<const char*>(stream.data()), size);
}

std::string hashEntry(const std::string & hash, const UINT32 base, const UINT32 size)
{
    std::string entry = hash + std::string(8, '\0');
    put(entry, hash.size(), base, 4);
    put(entry, hash.size() + 4, size, 4);
    return entry;
}

UINT32 sumOfBytes(const std::string & data, const size_t offset, const size_t size)
{
    UINT32 sum = 0;
    for (size_t i = offset; i < offset + size; i++)
        sum += (UINT8)data[i];
    return sum;
}

// A setting in the TI configuration, which its hash covers, and the timeout and address of a block, which the
// parser doesn't read
static const UINT32 TI_CONFIGURATION_SETTING = 0x12345678;
static const UINT16 TI_BLOCK_TIMEOUT = 100;
static const UINT16 TI_BLOCK_ADDRESS = 0x77;

std::string tiConfiguration(const UINT16 vendorId, const UINT16 productId)
{
    // The hash covers the configuration from its signature on
    const size_t hashed = offsetof(TI_CONFIGURATION, Signature);
    std::string data(TI_CONFIGURATION_SIZE - hashed, '\0');
    put(data, 0, TI_CONFIGURATION_SIGNATURE, 4);
    put(data, offsetof(TI_CONFIGURATION, UsbVendorId) - hashed, vendorId, 2);
    put(data, offsetof(TI_CONFIGURATION, UsbProductId) - hashed, productId, 2);
    put(data, 0x100, TI_CONFIGURATION_SETTING, 4);
    std::string hash(SHA256_HASH_SIZE, '\0');
    sha256(data.data(), (unsigned long)data.size(), &hash[0]);
    return std::string(offsetof(TI_CONFIGURATION, Hash), '\0') + hash + data;
}

std::string tiBlockHeader(const UINT16 number, const UINT16 size)
{
    std::string header(sizeof(TI_BLOCK_HEADER), '\0');
    put(header, offsetof(TI_BLOCK_HEADER, Number), number, 2);
    put(header, offsetof(TI_BLOCK_HEADER, Size), size, 2);
    put(header, offsetof(TI_BLOCK_HEADER, Timeout), TI_BLOCK_TIMEOUT, 2);
    put(header, offsetof(TI_BLOCK_HEADER, Address), TI_BLOCK_ADDRESS, 2);
    return header;
}

UModelIndex parseOneController(TreeModel & model, FfsParser & parser, const std::string & firmware,
                               const UINT8 type)
{
    const UByteArray image =
        imageWithControllerFirmware(std::string(0x41, '\x11') + firmware + std::string(0x20, '\x22'));
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    return firstItem(model, type);
}

std::string sha2(const std::string & data, const bool large)
{
    UINT8 hash[SHA384_HASH_SIZE] = { 0 };
    if (large)
        sha384(data.data(), (unsigned long)data.size(), hash);
    else
        sha256(data.data(), (unsigned long)data.size(), hash);
    const size_t size = large ? SHA384_HASH_SIZE : SHA256_HASH_SIZE;
    return std::string(reinterpret_cast<const char*>(hash), size);
}

int countItems(const TreeModel & model, const UINT8 type, const UModelIndex & index)
{
    int count = index.isValid() && model.type(index) == type ? 1 : 0;
    for (int i = 0; i < model.rowCount(index); i++)
        count += countItems(model, type, model.index(i, 0, index));
    return count;
}

UModelIndex firstItem(const TreeModel & model, const UINT8 type, const UModelIndex & index)
{
    if (index.isValid() && model.type(index) == type)
        return index;
    for (int i = 0; i < model.rowCount(index); i++) {
        const UModelIndex found = firstItem(model, type, model.index(i, 0, index));
        if (found.isValid())
            return found;
    }
    return UModelIndex();
}

UModelIndex firstOfSubtype(const TreeModel & model, const UINT8 type, const UINT8 subtype,
                           const UModelIndex & index)
{
    if (index.isValid() && model.type(index) == type && model.subtype(index) == subtype)
        return index;
    for (int i = 0; i < model.rowCount(index); i++) {
        const UModelIndex found = firstOfSubtype(model, type, subtype, model.index(i, 0, index));
        if (found.isValid())
            return found;
    }
    return UModelIndex();
}

std::vector<UModelIndex> childrenOf(const TreeModel & model, const UModelIndex & index)
{
    std::vector<UModelIndex> children;
    for (int i = 0; i < model.rowCount(index); i++)
        children.push_back(model.index(i, 0, index));
    return children;
}

// The microcode updates here are dated 15 June 2020, in BCD, for the processor of family 6, model 9Ah and
// stepping 3. The bytes of their data grow by 7 from one to the next, so that neighbors differ
static const UINT16 MICROCODE_YEAR = 0x2020;
static const UINT8 MICROCODE_DAY = 0x15;
static const UINT8 MICROCODE_MONTH = 0x06;
static const UINT32 MICROCODE_PROCESSOR = 0x000906A3;
static const size_t MICROCODE_DATA_STEP = 7;

std::string microcodeUpdate(const UINT32 dataSize, const UINT32 totalSize)
{
    std::string update(totalSize, '\0');
    put(update, offsetof(INTEL_MICROCODE_HEADER, HeaderType), INTEL_MICROCODE_HEADER_VERSION_1, 4);
    put(update, offsetof(INTEL_MICROCODE_HEADER, DateYear), MICROCODE_YEAR, 2);
    update[offsetof(INTEL_MICROCODE_HEADER, DateDay)] = MICROCODE_DAY;
    update[offsetof(INTEL_MICROCODE_HEADER, DateMonth)] = MICROCODE_MONTH;
    put(update, offsetof(INTEL_MICROCODE_HEADER, ProcessorSignature), MICROCODE_PROCESSOR, 4);
    put(update, offsetof(INTEL_MICROCODE_HEADER, LoaderRevision), INTEL_MICROCODE_LOADER_REVISION_1, 4);
    put(update, offsetof(INTEL_MICROCODE_HEADER, DataSize), dataSize, 4);
    put(update, offsetof(INTEL_MICROCODE_HEADER, TotalSize), totalSize, 4);
    for (size_t i = sizeof(INTEL_MICROCODE_HEADER); i < sizeof(INTEL_MICROCODE_HEADER) + dataSize; i++)
        update[i] = (char)(i * MICROCODE_DATA_STEP);
    UINT32 sum = 0;
    for (size_t i = 0; i < update.size(); i += 4)
        sum += littleEndianValue<UINT32>(reinterpret_cast<const uint8_t*>(&update[i]));
    put(update, offsetof(INTEL_MICROCODE_HEADER, Checksum), (UINT32)(0 - sum), 4);
    return update;
}

std::string microcodeFor(const UINT32 cpuId, const UINT32 size)
{
    std::string update = microcodeUpdate(size - (UINT32)sizeof(INTEL_MICROCODE_HEADER), size);
    INTEL_MICROCODE_HEADER header = { };
    memcpy(&header, update.data(), sizeof(header));
    put(update, offsetof(INTEL_MICROCODE_HEADER, ProcessorSignature), cpuId, 4);
    put(update, offsetof(INTEL_MICROCODE_HEADER, Checksum),
        (UINT32)(header.Checksum + MICROCODE_PROCESSOR - cpuId), 4);
    return update;
}

std::string amiMicrocodeTable(const UINT32 alignment)
{
    std::string table = std::string("MPDT") + std::string(sizeof(AMI_MICROCODE_TABLE) - 4, '\0');
    put(table, offsetof(AMI_MICROCODE_TABLE, Alignment), alignment, 4);
    put(table, offsetof(AMI_MICROCODE_TABLE, TableSize), table.size(), 2);
    return table;
}

std::string microcodeImage(const std::vector<std::string> & parts, const UINT32 room, const bool hasTable,
                           const std::vector<UINT32> & entryOffsets)
{
    const size_t roomBehind = 0x800;
    std::vector<std::string> behind;
    behind.push_back(ffsFile(PAD_FILE_GUID_BYTE, EFI_FV_FILETYPE_PAD,
                             std::string(roomBehind - sizeof(EFI_FFS_FILE_HEADER), '\xFF')));
    behind.push_back(ffsFile('M', EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, std::string(0x100, 'M'))));
    return microcodeImageWith(parts, room, hasTable, entryOffsets, behind);
}

static const size_t MICROCODE_IMAGE_SIZE = 0x10000;

// The updates in a raw file, then other files, and the FIT in the last one
static std::string imageOfMicrocodeFiles(const std::string & updates, const std::vector<std::string> & filesBehind,
                                         const std::string & fit)
{
    const size_t fileHeader = sizeof(EFI_FFS_FILE_HEADER);
    const size_t firstPad = MICROCODE_FILE_BODY - fileHeader - VOLUME_HEADER_SIZE;
    std::vector<std::string> files;
    files.push_back(ffsFile(PAD_FILE_GUID_BYTE, EFI_FV_FILETYPE_PAD, std::string(firstPad - fileHeader, '\xFF')));
    files.push_back(ffsFile('U', EFI_FV_FILETYPE_RAW, updates));
    files.insert(files.end(), filesBehind.begin(), filesBehind.end());
    size_t fitPlace = VOLUME_HEADER_SIZE + fileHeader;
    for (size_t i = 0; i < files.size(); i++)
        fitPlace += ALIGN8(files[i].size());
    files.push_back(ffsFile('F', EFI_FV_FILETYPE_RAW, fit));
    return topVolume(files, topAddress(MICROCODE_IMAGE_SIZE, fitPlace), MICROCODE_IMAGE_SIZE);
}

std::string microcodeImageWithFit(const std::vector<std::string> & updates, const UINT32 room,
                                  const std::string & fit)
{
    std::string body;
    for (size_t i = 0; i < updates.size(); i++)
        body += updates[i];
    return imageOfMicrocodeFiles(body + std::string(room, '\xFF'), std::vector<std::string>(), fit);
}

std::string microcodeImageWith(const std::vector<std::string> & parts, const UINT32 room, const bool hasTable,
                               const std::vector<UINT32> & entryOffsets,
                               const std::vector<std::string> & filesBehind)
{
    std::string body;
    for (size_t i = 0; i < parts.size(); i++)
        body += parts[i];
    body += std::string(room, '\xFF');
    if (hasTable)
        body += amiMicrocodeTable(0x10);
    std::vector<std::pair<UINT64, UINT8>> entries;
    for (size_t i = 0; i < entryOffsets.size(); i++) {
        const UINT32 address = topAddress(MICROCODE_IMAGE_SIZE, MICROCODE_FILE_BODY + entryOffsets[i]);
        entries.push_back(std::make_pair((UINT64)address, (UINT8)INTEL_FIT_TYPE_MICROCODE));
    }
    return imageOfMicrocodeFiles(body, filesBehind, fitTable(entries));
}

std::string imageWithPointer(const std::string & update, const UINT32 place, const bool hasData)
{
    const UINT32 half = 0x10000;
    const UINT32 fitPlace = 0x2000;
    const std::vector<std::pair<UINT64, UINT8>> entries = {
        { topAddress(2 * half, 0), (UINT8)INTEL_FIT_TYPE_MICROCODE },
        { topAddress(2 * half, place), (UINT8)INTEL_FIT_TYPE_BIOS_STARTUP_MODULE }
    };
    std::string image = update + std::string(0x800, '\xFF');
    if (hasData)
        image += std::string(0x200, '\xAA') + std::string(fitPlace - image.size() - 0x200, '\xBB');
    image += std::string(fitPlace - image.size(), '\xFF') + fitTable(entries);
    image += std::string(half - image.size(), '\xFF');
    return image + topVolume(std::vector<std::string>(), topAddress(2 * half, fitPlace));
}

std::string infoWithoutHashing(TreeModel & model, const UByteArray & image, const UINT8 list,
                               const UModelIndex & item, void (*verify)(ParserContext &))
{
    ParserContext context(&model);
    context.openedImage = image;
    context.hashingBudget = 0;
    context.verifyLater(list, item);
    const size_t before = str(model.info(item)).size();
    verify(context);
    return str(model.info(item)).substr(before) + "\n";
}

bool hasMessage(const FfsParser & parser, const std::string & text)
{
    const std::vector<Message> messages = parser.getMessages();
    for (size_t i = 0; i < messages.size(); i++)
        if (str(messages[i].text).find(text) != std::string::npos)
            return true;
    return false;
}

size_t countMessages(const FfsParser & parser, const std::string & text, const UModelIndex & index)
{
    size_t count = 0;
    const std::vector<Message> messages = parser.getMessages();
    for (size_t i = 0; i < messages.size(); i++) {
        if (str(messages[i].text).find(text) != std::string::npos
            && (!index.isValid() || messages[i].index.internalPointer() == index.internalPointer()))
            count++;
    }
    return count;
}

bool unknownVolumeData(const FfsParser & parser)
{
    return hasMessage(parser, "Non-UEFI data found in volume free space");
}

size_t messageCount(const FfsParser & parser, const std::string & text)
{
    const std::vector<Message> messages = parser.getMessages();
    size_t count = 0;
    for (size_t i = 0; i < messages.size(); i++)
        if (str(messages[i].text).find(text) != std::string::npos)
            count++;
    return count;
}

int messageLevel(const FfsParser & parser, const std::string & text)
{
    const std::vector<Message> messages = parser.getMessages();
    for (size_t i = 0; i < messages.size(); i++)
        if (str(messages[i].text).find(text) != std::string::npos)
            return messages[i].level;
    return -1;
}

int messagePosition(const FfsParser & parser, const UINT32 number)
{
    const std::vector<Message> messages = parser.getMessages();
    for (size_t i = 0; i < messages.size(); i++)
        if (messages[i].number == number)
            return (int)i;
    return -1;
}

std::string messagesAbout(const FfsParser & parser, const UModelIndex & index)
{
    const std::vector<Message> messages = parser.getMessages();
    std::string lines;
    for (size_t i = 0; i < messages.size(); i++) {
        if (messages[i].index == index)
            lines += str(messageNumberToUString(messages[i].number)
                         + UString(" ")
                         + messageLevelToUString(messages[i].level)
                         + UString("\n"));
    }
    return lines;
}

std::vector<UModelIndex> itemsWithMessage(const FfsParser & parser, const UINT32 number)
{
    std::vector<UModelIndex> items;
    const std::vector<Message> messages = parser.getMessages();
    for (size_t i = 0; i < messages.size(); i++) {
        if (messages[i].number != number)
            continue;
        // Its row can have changed since the message was added, as items were added in front of it
        const UModelIndex & index = messages[i].index;
        if (index.isValid())
            items.push_back(static_cast<const TreeModel*>(index.model())->updatedIndex(&index));
        else
            items.push_back(index);
    }
    return items;
}

std::vector<PIN_RECORD> pinsOf(const TreeModel & model, const UModelIndex & index)
{
    std::vector<PIN_RECORD> pins;
    const std::vector<ItemRecord> found = model.records(index, RecordKinds::Pin);
    for (size_t i = 0; i < found.size(); i++) {
        PIN_RECORD pinRecord = { };
        if (ByteReader(found[i].data).read(0, pinRecord))
            pins.push_back(pinRecord);
    }
    return pins;
}

size_t countPins(const TreeModel & model, const UModelIndex & index)
{
    size_t count = index.isValid() ? pinsOf(model, index).size() : 0;
    for (int i = 0; i < model.rowCount(index); i++)
        count += countPins(model, model.index(i, 0, index));
    return count;
}

std::vector<REFERENCE_RECORD> referencesOf(const TreeModel & model, const UModelIndex & index)
{
    std::vector<REFERENCE_RECORD> references;
    const std::vector<ItemRecord> found = model.records(index, RecordKinds::Reference);
    for (size_t i = 0; i < found.size(); i++) {
        REFERENCE_RECORD referenceRecord = { };
        if (ByteReader(found[i].data).read(0, referenceRecord))
            references.push_back(referenceRecord);
    }
    return references;
}

std::vector<INTEGRITY_RECORD> integrityOf(const TreeModel & model, const UModelIndex & index)
{
    std::vector<INTEGRITY_RECORD> integrity;
    const std::vector<ItemRecord> found = model.records(index, RecordKinds::Integrity);
    for (size_t i = 0; i < found.size(); i++) {
        INTEGRITY_RECORD integrityRecord = { };
        if (ByteReader(found[i].data).read(0, integrityRecord))
            integrity.push_back(integrityRecord);
    }
    return integrity;
}

std::vector<INTEGRITY_RECORD> integrityOf(const TreeModel & model, const UModelIndex & index,
                                          const UINT8 mechanism)
{
    std::vector<INTEGRITY_RECORD> integrity;
    const std::vector<INTEGRITY_RECORD> all = integrityOf(model, index);
    for (size_t i = 0; i < all.size(); i++) {
        if (all[i].mechanism == mechanism)
            integrity.push_back(all[i]);
    }
    return integrity;
}

static void addResults(const TreeModel & model, const UINT8 mechanism, const UModelIndex & index,
                       std::set<UINT8> & results)
{
    const std::vector<INTEGRITY_RECORD> records = integrityOf(model, index, mechanism);
    for (size_t i = 0; i < records.size(); i++)
        results.insert(records[i].result);
    for (int i = 0; i < model.rowCount(index); i++)
        addResults(model, mechanism, model.index(i, 0, index), results);
}

UINT8 commonResult(const TreeModel & model, const UINT8 mechanism, const UModelIndex & index)
{
    std::set<UINT8> results;
    addResults(model, mechanism, index, results);
    return results.size() == 1 ? *results.begin() : 0;
}

bool hasUnplacedHash(const TreeModel & model, const UModelIndex & item, const UINT8 mechanism, const UINT8 result)
{
    const std::vector<INTEGRITY_RECORD> records = integrityOf(model, item, mechanism);
    return records.size() == 1 && records[0].offset == 0 && records[0].size == 0 && records[0].result == result;
}

static const char* hashAlgorithmName(const UINT16 algorithm)
{
    switch (algorithm) {
        case TCG_HASH_ALGORITHM_ID_SHA1:   return "SHA-1";
        case TCG_HASH_ALGORITHM_ID_SHA256: return "SHA-256";
        case TCG_HASH_ALGORITHM_ID_SHA384: return "SHA-384";
        case TCG_HASH_ALGORITHM_ID_SHA512: return "SHA-512";
        default:                           return "other";
    }
}

std::string ownProtections(const TreeModel & model, const UModelIndex & item)
{
    static const char* const results[] = { "", "valid", "invalid", "not verified" };
    const UINT32 base = model.base(item);
    const std::vector<INTEGRITY_RECORD> covered = integrityOf(model, item);
    const std::vector<ItemRecord> blocks = model.records(item, RecordKinds::SignatureBlock);
    std::string lines;
    for (size_t i = 0; i < covered.size(); i++) {
        SIGNATURE_BLOCK_RECORD own = { };
        for (size_t j = 0; j < blocks.size() && own.group != covered[i].group; j++)
            (void)ByteReader(blocks[j].data).read(0, own);
        REQUIRE(covered[i].result <= IntegrityResults::NotVerified);
        const bool isHash = covered[i].mechanism == IntegrityMechanisms::ControllerHash
            || covered[i].mechanism == IntegrityMechanisms::DescriptorHash
            || covered[i].mechanism == IntegrityMechanisms::PfrContentHash;
        const char* kind = isHash ? "hash" : "signature";
        lines += str(usprintf("%s %s %s %Xh+%Xh", hashAlgorithmName(covered[i].algorithm), kind,
                              results[covered[i].result], covered[i].offset - base, covered[i].size));
        if (own.size != 0 && own.group == covered[i].group)
            lines += str(usprintf(" own %Xh+%Xh", own.offset - base, own.size));
        lines += "\n";
    }
    return lines;
}

// The ranges of a group of integrity records, in their order, from any item
static void collectRanges(const TreeModel & model, const UModelIndex & index, const UINT32 group,
                          std::vector<INTEGRITY_RECORD> & ranges)
{
    const std::vector<INTEGRITY_RECORD> found = integrityOf(model, index);
    for (size_t i = 0; i < found.size(); i++) {
        if (found[i].group == group)
            ranges.push_back(found[i]);
    }
    for (int i = 0; i < model.rowCount(index); i++)
        collectRanges(model, model.index(i, 0, index), group, ranges);
}

std::string hashOfDescriptor(const std::string & descriptor)
{
    std::string hashed = descriptor;
    hashed.replace(FLASH_DESCRIPTOR_HASH_OFFSET, SHA256_HASH_SIZE, std::string(SHA256_HASH_SIZE, '\xFF'));
    for (size_t i = 0; i < hashed.size(); i += sizeof(UINT32))
        std::reverse(hashed.begin() + i, hashed.begin() + i + sizeof(UINT32));
    const std::string hash = sha2(hashed, false);
    return std::string(hash.rbegin(), hash.rend());
}

// The region of a hash that has FFh in place of everything its ranges leave out
static UByteArray withErasedGaps(const TreeModel & model, const UModelIndex & item,
                                 const std::vector<INTEGRITY_RECORD> & ranges, const UByteArray & image,
                                 std::string & lines)
{
    HASHED_REGION_RECORD region = { };
    REQUIRE(model.record(item, region));
    lines += str(usprintf(" in %Xh+%Xh", region.offset, region.size));
    std::string bytes(region.size, '\xFF');
    for (size_t i = 0; i < ranges.size(); i++) {
        const UByteArray range = image.mid((int)ranges[i].offset, (int)ranges[i].size);
        bytes.replace(ranges[i].offset - region.offset, ranges[i].size, range.constData(), (size_t)range.size());
    }
    return toBytes(bytes);
}

std::string storedHashes(const TreeModel & model, const UModelIndex & item, const UByteArray & image)
{
    const UByteArray bytes = model.header(item) + model.body(item) + model.tail(item);
    const std::vector<ItemRecord> records = model.records(item, RecordKinds::StoredHash);
    std::string lines;
    for (size_t i = 0; i < records.size(); i++) {
        STORED_HASH_RECORD stored = { };
        REQUIRE(ByteReader(records[i].data).read(0, stored));
        std::vector<INTEGRITY_RECORD> ranges;
        collectRanges(model, model.index(0, 0), stored.group, ranges);
        lines += str(usprintf("%s at %Xh over", hashAlgorithmName(stored.algorithm), stored.offset));
        UByteArray covered;
        for (size_t j = 0; j < ranges.size(); j++) {
            lines += str(usprintf(" %Xh+%Xh", ranges[j].offset, ranges[j].size));
            covered += image.mid((int)ranges[j].offset, (int)ranges[j].size);
        }
        if (stored.form == StoredHashForms::ErasedGaps)
            covered = withErasedGaps(model, item, ranges, image, lines);
        UByteArray hash = hashOf(stored.algorithm, covered);
        if (stored.form == StoredHashForms::FlashDescriptor)
            hash = toBytes(hashOfDescriptor(std::string(covered.constData(), covered.size())));
        const bool isRight = bytes.mid((int)stored.offset, hash.size()) == hash;
        lines += isRight ? ": right\n" : ": wrong\n";
    }
    return lines;
}

bool isCoveredBySignature(const TreeModel & model, const UModelIndex & index, const UINT32 blockOffset,
                          const UINT32 blockSize, const UINT8 result)
{
    std::set<UINT32> groups;
    const std::vector<INTEGRITY_RECORD> parts = integrityOf(model, index);
    for (size_t i = 0; i < parts.size(); i++)
        groups.insert(parts[i].group);
    const std::vector<ItemRecord> blocks = model.records(index, RecordKinds::SignatureBlock);
    for (size_t i = 0; i < blocks.size(); i++) {
        SIGNATURE_BLOCK_RECORD blockRecord = { };
        if (!ByteReader(blocks[i].data).read(0, blockRecord)
            || blockRecord.offset != model.base(index) + blockOffset
            || blockRecord.size != blockSize
            || groups.erase(blockRecord.group) != 1)
            return false;
    }
    return !blocks.empty()
        && groups.empty()
        && model.coverage(index) == ItemCoverage::Full
        && model.coverageResult(index) == result;
}

size_t countIntegrity(const TreeModel & model, const UModelIndex & index)
{
    size_t count = model.records(index, RecordKinds::Integrity).size();
    for (int i = 0; i < model.rowCount(index); i++)
        count += countIntegrity(model, model.index(i, 0, index));
    return count;
}

// The exponent of the RSA keys here, 65537, which nearly every RSA key has
static const UINT32 RSA_KEY_EXPONENT = 0x10001;

// A Boot Guard v2 key signature: a 2048-bit RSA key of modulus bytes C3h and exponent 10001h, and a signature
// that doesn't verify
std::string keySignatureV2()
{
    std::string signature = std::string(1 + 2 + 1 + 2 + 4, '\0')
        + std::string(256, '\xC3')
        + std::string(2, '\0')
        + std::string(1 + 2 + 2, '\0')
        + std::string(256, '\x3C');
    signature[offsetof(INTEL_BOOT_GUARD_KEY_HEADER, Version)] = INTEL_BOOT_GUARD_KEY_VERSION;
    put(signature, offsetof(INTEL_BOOT_GUARD_KEY_HEADER, KeyAlgorithm), INTEL_BOOT_GUARD_KEY_ALGORITHM_RSA, 2);
    signature[offsetof(INTEL_BOOT_GUARD_KEY_HEADER, KeyVersion)] = INTEL_BOOT_GUARD_KEY_VERSION;
    put(signature, offsetof(INTEL_BOOT_GUARD_KEY_HEADER, KeySize), 2048, 2);
    put(signature, sizeof(INTEL_BOOT_GUARD_KEY_HEADER), RSA_KEY_EXPONENT, 4);
    // The header of the signature follows the exponent and the modulus
    const size_t at = sizeof(INTEL_BOOT_GUARD_KEY_HEADER) + sizeof(UINT32) + 256;
    put(signature, at + offsetof(INTEL_BOOT_GUARD_SIGNATURE_HEADER, Scheme), TCG_SIGNATURE_SCHEME_ID_RSASSA, 2);
    signature[at + offsetof(INTEL_BOOT_GUARD_SIGNATURE_HEADER, Version)] = INTEL_BOOT_GUARD_KEY_VERSION;
    put(signature, at + offsetof(INTEL_BOOT_GUARD_SIGNATURE_HEADER, KeySize), 2048, 2);
    put(signature, at + offsetof(INTEL_BOOT_GUARD_SIGNATURE_HEADER, HashAlgorithm), TCG_HASH_ALGORITHM_ID_SHA256,
        2);
    return signature;
}

// The Key Manifest here is of version 2.1, and of security version 3
static const UINT8 KEY_MANIFEST_V2_VERSION = 0x21;
static const UINT8 KEY_MANIFEST_SVN = 3;

// A Boot Guard v2 Key Manifest with one hash and a 2048-bit key signature that doesn't verify
std::string keyManifestV2()
{
    std::string manifest("__KEYM__");
    manifest.resize(sizeof(INTEL_KEY_MANIFEST_V2_HEADER) + sizeof(INTEL_KEY_MANIFEST_HASH_HEADER), '\0');
    manifest += std::string(SHA256_HASH_SIZE, '\x5A');
    manifest[offsetof(INTEL_KEY_MANIFEST_V2_HEADER, Header.Version)] = KEY_MANIFEST_V2_VERSION;
    put(manifest, offsetof(INTEL_KEY_MANIFEST_V2_HEADER, Header.KeySignatureOffset), manifest.size(), 2);
    manifest[offsetof(INTEL_KEY_MANIFEST_V2_HEADER, KmVersion)] = 1;
    manifest[offsetof(INTEL_KEY_MANIFEST_V2_HEADER, KmSvn)] = KEY_MANIFEST_SVN;
    manifest[offsetof(INTEL_KEY_MANIFEST_V2_HEADER, KmId)] = 1;
    put(manifest, offsetof(INTEL_KEY_MANIFEST_V2_HEADER, FpfHashAlgorithm), TCG_HASH_ALGORITHM_ID_SHA256, 2);
    put(manifest, offsetof(INTEL_KEY_MANIFEST_V2_HEADER, HashCount), 1, 2);
    const size_t hash = sizeof(INTEL_KEY_MANIFEST_V2_HEADER);
    put(manifest, hash + offsetof(INTEL_KEY_MANIFEST_HASH_HEADER, Usage), INTEL_KEY_MANIFEST_USAGE_BOOT_POLICY, 8);
    put(manifest, hash + offsetof(INTEL_KEY_MANIFEST_HASH_HEADER, HashAlgorithm), TCG_HASH_ALGORITHM_ID_SHA256, 2);
    put(manifest, hash + offsetof(INTEL_KEY_MANIFEST_HASH_HEADER, HashSize), SHA256_HASH_SIZE, 2);
    return manifest + keySignatureV2();
}

UModelIndex fitEntry(const TreeModel & model, const int number)
{
    return model.index(number - 1, 0, firstItem(model, Types::IntelFit));
}

std::string fitEntryInfo(const TreeModel & model, const int number)
{
    return str(model.info(fitEntry(model, number))) + "\n";
}

UModelIndex fitTarget(const TreeModel & model, const int number)
{
    const UModelIndex entry = fitEntry(model, number);
    const std::vector<REFERENCE_RECORD> references = referencesOf(model, entry);
    ReferenceTarget target;
    if (references.size() != 1 || !resolveReference(&model, entry, references[0], target))
        return UModelIndex();
    return target.item;
}

// The RSA key of the ACMs of version 3.0 here, of 3072 bits
static const UINT32 ACM_V3_KEY_DWORDS = 0x60;

std::string acmV3(const UINT32 moduleDwords, const size_t length)
{
    std::string acm(length, '\0');
    put(acm, offsetof(INTEL_ACM_HEADER, ModuleType), INTEL_ACM_MODULE_TYPE, 2);
    put(acm, offsetof(INTEL_ACM_HEADER, ModuleSubtype), INTEL_ACM_SUBTYPE_STARTUP, 2);
    put(acm, offsetof(INTEL_ACM_HEADER, HeaderSize), ACM_V3_HEADER_DWORDS, 4);
    put(acm, offsetof(INTEL_ACM_HEADER, HeaderVersion), INTEL_ACM_HEADER_VERSION_3_0, 4);
    put(acm, offsetof(INTEL_ACM_HEADER, ModuleVendor), INTEL_ACM_VENDOR, 4);
    put(acm, offsetof(INTEL_ACM_HEADER, ModuleSize), moduleDwords, 4);
    put(acm, offsetof(INTEL_ACM_HEADER, KeySize), ACM_V3_KEY_DWORDS, 4);
    return acm;
}

UByteArray componentImage(const std::string & component)
{
    const std::string data(8, '\x3C');
    return toBytes(
        topVolume(std::vector<std::string>(1, ffsFile('G', EFI_FV_FILETYPE_RAW, data + component + data))));
}

UByteArray manifestImage(const std::vector<std::string> & manifests, const std::vector<size_t> & listed,
                         const UINT8 type, const UINT32 entrySize)
{
    std::vector<std::string> files;
    files.push_back(ffsFile('A', EFI_FV_FILETYPE_RAW, std::string(16, 'x')));
    std::vector<size_t> bodies;
    size_t offset = VOLUME_HEADER_SIZE + files[0].size();
    for (size_t i = 0; i < manifests.size(); i++) {
        files.push_back(ffsFile((UINT8)('B' + i), EFI_FV_FILETYPE_RAW, manifests[i]));
        bodies.push_back(offset + sizeof(EFI_FFS_FILE_HEADER));
        offset += ALIGN8(sizeof(EFI_FFS_FILE_HEADER) + manifests[i].size());
    }
    std::vector<std::pair<UINT64, UINT8>> entries;
    for (size_t i = 0; i < listed.size(); i++)
        entries.push_back(std::make_pair((UINT64)topAddress(0x10000, bodies[listed[i]]), type));
    const UINT32 size = entrySize ? entrySize : (UINT32)manifests[0].size();
    files.push_back(ffsFile('F', EFI_FV_FILETYPE_RAW, fitTable(entries, size)));
    return toBytes(topVolume(files, topAddress(0x10000, offset + sizeof(EFI_FFS_FILE_HEADER))));
}

const char* const keyManifestSignature17 =
    "B4AC777D9A4C62658542D9297521C0793FC52CF20B25648AEC6CEF04FA641558DFA2E75AB69F34F83A2F17D46A52F075"
    "89BD81E0396F77FC3DA0DBEE7C5741F3CF4459665DD60932CBF6167F79C15B36BFD0F70517223B0E1247E0C5F23EDE14"
    "FF1AC390AC849F6479EFAE2AF8423B787DCFD255AEBEBCBD89D4077052807BC3454394195766E48CA362A5A50CF73855"
    "371765EE6FBCCD7FBE5C21989280A4B858C60FDDF6714689BA90E774D5F0D906A5C31FA1D8B190278C0E9CF4058B5740"
    "BFDF00C7F5831DEF194F27C1B4E57E989D508F552E43F503316B3C07E46BD2FAF94FA2BC188785BF922BDFF880F71B45"
    "643CFD96F4BA72D8F4FA3328C3787247";
const char* const keyManifestSignature65537 =
    "3F5BF027FC6CD441540733A0259E98A8C040CBE6C96BB84D4A52F6BB41BAB56AF9F9C409519DE4FE5F8FD993BED5048D"
    "EEF335E389781150F25224E992BDB15686CC1270AF3485C81EFB83B6FB6CFF8A5F4DA1D39B1F6E0C085E9B3BC7C3AAC6"
    "2A6C7831554C4BD997F1267920261C10545DD96E1B2568D1598CAB140339A094FDA7F68B4E3D9D8C68F476C9BB936A21"
    "EE32FD2C82CE40B81CD78DC1BECE47C93D281CCAE6E48558CE5FBA3DBF3FDC2C0586D7FCD3D596DED24622FBAC4FDA69"
    "0AA6B924C8AF5D086ED1555AF6C788B2F11E9DD50320E27DA140F53B6C0F0B1DD18DB8AB257E72E6AF5717BDD39ACB8C"
    "D5D36A305F45E864513A7C36EA13427E";

std::string keyManifestV1(const char* signatureHex)
{
    const std::string modulus = bytesOfHex(manifestKeyModulus);
    std::string manifest = std::string("__KEYM__") + std::string(8, '\0') + std::string(SHA256_HASH_SIZE, '\x5A');
    manifest[offsetof(INTEL_KEY_MANIFEST_V1_HEADER, Version)] = 0x10;
    manifest[offsetof(INTEL_KEY_MANIFEST_V1_HEADER, KmVersion)] = 1;
    manifest[offsetof(INTEL_KEY_MANIFEST_V1_HEADER, KmId)] = 1;
    put(manifest, offsetof(INTEL_KEY_MANIFEST_V1_HEADER, HashAlgorithm), TCG_HASH_ALGORITHM_ID_SHA256, 2);
    put(manifest, offsetof(INTEL_KEY_MANIFEST_V1_HEADER, HashSize), SHA256_HASH_SIZE, 2);
    // The key header and the exponent
    std::string key(sizeof(INTEL_BOOT_GUARD_KEY_HEADER) + sizeof(UINT32), '\0');
    key[offsetof(INTEL_BOOT_GUARD_KEY_HEADER, Version)] = INTEL_BOOT_GUARD_KEY_VERSION;
    put(key, offsetof(INTEL_BOOT_GUARD_KEY_HEADER, KeyAlgorithm), INTEL_BOOT_GUARD_KEY_ALGORITHM_RSA, 2);
    key[offsetof(INTEL_BOOT_GUARD_KEY_HEADER, KeyVersion)] = INTEL_BOOT_GUARD_KEY_VERSION;
    put(key, offsetof(INTEL_BOOT_GUARD_KEY_HEADER, KeySize), modulus.size() * 8, 2);
    put(key, sizeof(INTEL_BOOT_GUARD_KEY_HEADER), RSA_KEY_EXPONENT, 4);
    std::string signature(sizeof(INTEL_BOOT_GUARD_SIGNATURE_HEADER), '\0');
    put(signature, offsetof(INTEL_BOOT_GUARD_SIGNATURE_HEADER, Scheme), TCG_SIGNATURE_SCHEME_ID_RSASSA, 2);
    signature[offsetof(INTEL_BOOT_GUARD_SIGNATURE_HEADER, Version)] = INTEL_BOOT_GUARD_KEY_VERSION;
    put(signature, offsetof(INTEL_BOOT_GUARD_SIGNATURE_HEADER, KeySize), modulus.size() * 8, 2);
    put(signature, offsetof(INTEL_BOOT_GUARD_SIGNATURE_HEADER, HashAlgorithm), TCG_HASH_ALGORITHM_ID_SHA256, 2);
    return manifest + key + std::string(modulus.rbegin(), modulus.rend()) + signature + bytesOfHex(signatureHex);
}

std::string bootPolicyV1(const std::string & ibbHash, const SegmentList & segments)
{
    std::string policy = std::string("__ACBP__") + std::string(8, '\0');
    policy[offsetof(INTEL_BOOT_POLICY_V1_HEADER, Version)] = 0x10;
    put(policy, offsetof(INTEL_BOOT_POLICY_V1_HEADER, NemDataSize), 0x10, 2);
    std::string ibbs("__IBBS__");
    ibbs.resize(sizeof(INTEL_BOOT_POLICY_V1_IBBS) + sizeof(INTEL_BOOT_POLICY_IBB_SEGMENT) * segments.size(), '\0');
    ibbs[offsetof(INTEL_BOOT_POLICY_V1_IBBS, Header.Version)] = 1;
    put(ibbs, offsetof(INTEL_BOOT_POLICY_V1_IBBS, PostIbbHash.HashAlgorithm), TCG_HASH_ALGORITHM_ID_SHA256, 2);
    put(ibbs, offsetof(INTEL_BOOT_POLICY_V1_IBBS, IbbHash.HashAlgorithm), TCG_HASH_ALGORITHM_ID_SHA256, 2);
    put(ibbs, offsetof(INTEL_BOOT_POLICY_V1_IBBS, IbbHash.HashSize), SHA256_HASH_SIZE, 2);
    ibbs.replace(offsetof(INTEL_BOOT_POLICY_V1_IBBS, IbbHashData), SHA256_HASH_SIZE, ibbHash);
    ibbs[offsetof(INTEL_BOOT_POLICY_V1_IBBS, SegmentCount)] = (char)segments.size();
    for (size_t i = 0; i < segments.size(); i++) {
        const size_t segment = sizeof(INTEL_BOOT_POLICY_V1_IBBS) + sizeof(INTEL_BOOT_POLICY_IBB_SEGMENT) * i;
        put(ibbs, segment + offsetof(INTEL_BOOT_POLICY_IBB_SEGMENT, Address), segments[i].first, 4);
        put(ibbs, segment + offsetof(INTEL_BOOT_POLICY_IBB_SEGMENT, Size), segments[i].second, 4);
    }
    return policy + ibbs + std::string("__PMSG__\x10") + keySignatureV2();
}

// The Boot Policy here is of version 2.3
static const UINT8 BOOT_POLICY_V2_VERSION = 0x23;

std::string bootPolicyV2(const UINT16 postIbbAlgorithm, const std::string & postIbbHash,
                         const HashList & ibbHashes, const SegmentList & segments, const std::string & elements)
{
    std::string ibbs("__IBBS__");
    ibbs.resize(sizeof(INTEL_BOOT_POLICY_V2_IBBS), '\0');
    ibbs[offsetof(INTEL_BOOT_POLICY_V2_IBBS, Header.Version)] = 0x20;
    ibbs += std::string(4, '\0') + postIbbHash + std::string(4 + 2 + 2, '\0');
    const size_t postIbb = sizeof(INTEL_BOOT_POLICY_V2_IBBS);
    put(ibbs, postIbb + offsetof(INTEL_BOOT_POLICY_HASH_HEADER, HashAlgorithm), postIbbAlgorithm, 2);
    put(ibbs, postIbb + offsetof(INTEL_BOOT_POLICY_HASH_HEADER, HashSize), postIbbHash.size(), 2);
    std::string hashes;
    for (size_t i = 0; i < ibbHashes.size(); i++) {
        std::string hash(4, '\0');
        put(hash, 0, ibbHashes[i].first, 2);
        put(hash, 2, ibbHashes[i].second.size(), 2);
        hashes += hash + ibbHashes[i].second;
    }
    put(ibbs, ibbs.size() - 4, hashes.size(), 2);
    put(ibbs, ibbs.size() - 2, ibbHashes.size(), 2);
    // The empty hash of the OBB, then the segments
    const size_t obbHash = sizeof(INTEL_BOOT_POLICY_HASH_HEADER);
    ibbs += hashes + std::string(obbHash + sizeof(INTEL_BOOT_POLICY_V2_IBB_SEGMENTS), '\0');
    ibbs[ibbs.size() - 1] = (char)segments.size();
    for (size_t i = 0; i < segments.size(); i++) {
        std::string segment(sizeof(INTEL_BOOT_POLICY_IBB_SEGMENT), '\0');
        put(segment, offsetof(INTEL_BOOT_POLICY_IBB_SEGMENT, Address), segments[i].first, 4);
        put(segment, offsetof(INTEL_BOOT_POLICY_IBB_SEGMENT, Size), segments[i].second, 4);
        ibbs += segment;
    }
    put(ibbs, offsetof(INTEL_BOOT_POLICY_V2_ELEMENT_HEADER, TotalSize), ibbs.size(), 2);
    std::string pmsg = std::string("__PMSG__") + std::string(4, '\0');
    pmsg[offsetof(INTEL_BOOT_POLICY_V2_ELEMENT_HEADER, Version)] = 0x20;
    put(pmsg, offsetof(INTEL_BOOT_POLICY_V2_ELEMENT_HEADER, TotalSize), pmsg.size(), 2);
    const std::string signature = keySignatureV2();
    std::string header("__ACBP__");
    header.resize(sizeof(INTEL_BOOT_POLICY_V2_HEADER), '\0');
    header[offsetof(INTEL_BOOT_POLICY_V2_HEADER, Header.Version)] = BOOT_POLICY_V2_VERSION;
    put(header, offsetof(INTEL_BOOT_POLICY_V2_HEADER, Header.TotalSize), sizeof(INTEL_BOOT_POLICY_V2_HEADER), 2);
    put(header, offsetof(INTEL_BOOT_POLICY_V2_HEADER, Header.KeySignatureOffset),
        header.size() + ibbs.size() + elements.size() + pmsg.size(), 2);
    return header + ibbs + elements + pmsg + signature;
}

std::string ibbPolicy(const size_t listed, const bool right)
{
    std::string ibb;
    for (size_t i = 0; i < listed; i++)
        ibb += std::string(16, 'x');
    UINT8 computed[SHA256_HASH_SIZE];
    sha256(ibb.data(), (unsigned long)ibb.size(), computed);
    const std::string hash =
        right ? std::string(reinterpret_cast<const char*>(computed), SHA256_HASH_SIZE) : std::string(32, '\x5A');
    // The segments cover the body of the volume's first file
    const UINT32 body = (UINT32)(VOLUME_HEADER_SIZE + sizeof(EFI_FFS_FILE_HEADER));
    return bootPolicyV1(hash, SegmentList(listed, std::make_pair(topAddress(0x10000, body), (UINT32)0x10)));
}

std::vector<INTEGRITY_RECORD> ibbRecords(const TreeModel & model, const int entry)
{
    const std::vector<INTEGRITY_RECORD> all = integrityOf(model, fitTarget(model, entry));
    std::vector<INTEGRITY_RECORD> records;
    for (size_t i = 0; i < all.size(); i++) {
        if (all[i].mechanism == IntegrityMechanisms::BootGuardIbb)
            records.push_back(all[i]);
    }
    return records;
}

std::string pmdaElement(const std::string & tag, const UINT32 address, const UINT32 size)
{
    // The entry, then the header of its hash
    const size_t hash = sizeof(INTEL_BOOT_POLICY_PMDA_ENTRY_V3);
    std::string entry(hash + sizeof(INTEL_BOOT_POLICY_HASH_HEADER), '\0');
    entry.replace(0, 4, tag);
    put(entry, offsetof(INTEL_BOOT_POLICY_PMDA_ENTRY_V3, Address), address, 4);
    put(entry, offsetof(INTEL_BOOT_POLICY_PMDA_ENTRY_V3, Size), size, 4);
    put(entry, offsetof(INTEL_BOOT_POLICY_PMDA_ENTRY_V3, EntrySize), entry.size() + SHA256_HASH_SIZE, 2);
    put(entry, offsetof(INTEL_BOOT_POLICY_PMDA_ENTRY_V3, Version), 1, 2);
    put(entry, hash + offsetof(INTEL_BOOT_POLICY_HASH_HEADER, HashAlgorithm), TCG_HASH_ALGORITHM_ID_SHA256, 2);
    put(entry, hash + offsetof(INTEL_BOOT_POLICY_HASH_HEADER, HashSize), SHA256_HASH_SIZE, 2);
    // The ranges follow 2 reserved bytes
    const size_t pmda = 2;
    std::string body = std::string(pmda + sizeof(INTEL_BOOT_POLICY_PMDA), '\0') + entry;
    body += std::string(SHA256_HASH_SIZE, '\x5A');
    put(body, pmda + offsetof(INTEL_BOOT_POLICY_PMDA, TotalSize), body.size() - 4, 2);
    put(body, pmda + offsetof(INTEL_BOOT_POLICY_PMDA, Version), INTEL_BOOT_POLICY_PMDA_V3, 4);
    put(body, pmda + offsetof(INTEL_BOOT_POLICY_PMDA, EntryCount), 1, 4);
    std::string element = std::string("__PMDA__") + std::string(4, '\0');
    element[offsetof(INTEL_BOOT_POLICY_V2_ELEMENT_HEADER, Version)] = 0x20;
    put(element, offsetof(INTEL_BOOT_POLICY_V2_ELEMENT_HEADER, TotalSize), element.size() + body.size(), 2);
    return element + body;
}

// Made with the test key that EDK2 publishes. The first has the attributes that a signer needs, the type of the
// content and the hash of the data, and no signing time. openssl cms always adds one, so the attributes were
// signed with openssl dgst -sha256 -sign. The second comes from openssl cms -sign -binary -noattr -md sha384
static const char* const SIGNATURE_WITH_ATTRIBUTES =
    "3082065906092A864886F70D010702A082064A30820646020101310D300B0609608648016503040201300B06092A864886F70D01"
    "0701A082042F3082042B30820313A00302010202021003300D06092A864886F70D01010B05003074310B30090603550406130243"
    "4E310B300906035504080C02534831123010060355040A0C095469616E6F436F7265310E300C060355040B0C0545444B49493110"
    "300E06035504030C07546573745375623122302006092A864886F70D010901161365646B6969407469616E6F636F72652E6F7267"
    "301E170D3137303431303038333830345A170D3138303431303038333830345A3075310B300906035504061302434E310B300906"
    "035504080C02534831123010060355040A0C095469616E6F436F7265310E300C060355040B0C0545444B49493111300F06035504"
    "030C0854657374436572743122302006092A864886F70D010901161365646B6969407469616E6F636F72652E6F72673082012230"
    "0D06092A864886F70D01010105000382010F003082010A0282010100F7BED8D5FF4DFD2258C26060C5CCA163A2BDE5FD146C7D61"
    "CC07F812A7F593D91E283A0AC67A075EDFC0159E93CAC83803915BC14BF94C9186C9CA17FA0A8CC37B6B088B8DA7248EAF26D1B3"
    "C51D5978749A28BA51E648F0AC44C786FE95ACE0354F5A2228175BAF5CDE8C677CEDD21A1F82A3E71A32501741CB102ACFAB206F"
    "EEC8ADF5F21A359FDC96A711DD9A9D5D04547C493B744F2983E66334D6BFE564C6C12041EC87A4BB88C66CAC9BBE98FA16D10FFF"
    "C6320090B77CE0FE6383C84029C5C7359C84E1AB15CA1EAA07FF84B873A2246F6A5827BE37336E8DD6E2C805C050FF5B1A03A9BD"
    "65D66A07C8EB9BC39A1309D0FE27E430745975902906F8AF0203010001A381C53081C230090603551D1304023000301106096086"
    "480186F84201010404030205A0303306096086480186F842010D042616244F70656E53534C2047656E65726174656420436C6965"
    "6E74204365727469666963617465301D0603551D0E04160414C0084B828E22FF705ACFFA5F2110259CB6AF90F9301F0603551D23"
    "041830168014D69D66D6497CFA208D5D75692A410A7A035AA5EB300E0603551D0F0101FF0404030205E0301D0603551D25041630"
    "1406082B0601050507030206082B06010505070304300D06092A864886F70D01010B050003820101003BBD81DDA64F6EEB776930"
    "A02DE4CACA53D771567FF0BAA35A61032E72F40BA5C135D9F816321576C0E1E59A4DDF271ABB0A70FC4156916CBDCE4185904030"
    "3EB0635227DAFBD56145113FBEF78467CBA0734F3F9D92BBC84B859A2FFBCB675EDCFE03AC302654961A1DC437124A469C85A6F7"
    "784FD54C4CCE3149B8D5861E5BB5122283524A09164A7C1941581C220F7717D5FA948AF4224EABC4732AD8C6A78AE4A1E9C32324"
    "C19819FDBFE7C4F248879FAD74DED80DD3290476ECE6237D724E97F1FBBBEE074BD015080EDBF4D8A1479892868E47AD6A8D0B83"
    "26BB3F03F2214E2369D671E93CE92B43B30B68A83B6EC9E9176E5CC5E65418D20A2A0E292C318201F0308201EC020101307A3074"
    "310B300906035504061302434E310B300906035504080C02534831123010060355040A0C095469616E6F436F7265310E300C0603"
    "55040B0C0545444B49493110300E06035504030C07546573745375623122302006092A864886F70D010901161365646B69694074"
    "69616E6F636F72652E6F726702021003300B0609608648016503040201A04B301806092A864886F70D010903310B06092A864886"
    "F70D010701302F06092A864886F70D01090431220420BA709D671CC11DB6BE6FC0F7D2862219FAA4843B8764B8F02EB1DDC56AE7"
    "0429300D06092A864886F70D01010105000482010069340B4D39B183F57FD0829856375A21719956B4D6A7319C3F8BACFA8C5536"
    "48EB7307C2E3BF67F73A58E89C870576166BABFFCB34AD49ADFA64B0CD8B8981A1736F24F24D479B658D4B2CB0AAFA336557CF31"
    "6C170B52B2FD1D3B3120A5BE21B482ABACE525805941ED3A3278922FFD8B02F68CFD423E848A530BE646F5BED098331E55A96190"
    "F45C7954C16A1FE3C673501AADE083EE6FD160CACEB8D5D87FEEB4D2CED9B8B6BB075842691FA5A778F4A9815EDDEC2D7A0C231B"
    "1331D84127A549F3A10FACEBE69415845F1655D7A2DC435468401B86F29A5E3086B1F0F66322C8D305F23C9BA7AF0C9261872780"
    "A5189E1160B2ECCF0AE4D761CDE6064658";

static const char* const SIGNATURE_WITHOUT_ATTRIBUTES =
    "308205F9020101310D300B0609608648016503040202300B06092A864886F70D010701A082042F3082042B30820313A00302010202"
    "021003300D06092A864886F70D01010B05003074310B300906035504061302434E310B300906035504080C02534831123010060355"
    "040A0C095469616E6F436F7265310E300C060355040B0C0545444B49493110300E06035504030C0754657374537562312230200609"
    "2A864886F70D010901161365646B6969407469616E6F636F72652E6F7267301E170D3137303431303038333830345A170D31383034"
    "31303038333830345A3075310B300906035504061302434E310B300906035504080C02534831123010060355040A0C095469616E6F"
    "436F7265310E300C060355040B0C0545444B49493111300F06035504030C0854657374436572743122302006092A864886F70D0109"
    "01161365646B6969407469616E6F636F72652E6F726730820122300D06092A864886F70D01010105000382010F003082010A028201"
    "0100F7BED8D5FF4DFD2258C26060C5CCA163A2BDE5FD146C7D61CC07F812A7F593D91E283A0AC67A075EDFC0159E93CAC83803915B"
    "C14BF94C9186C9CA17FA0A8CC37B6B088B8DA7248EAF26D1B3C51D5978749A28BA51E648F0AC44C786FE95ACE0354F5A2228175BAF"
    "5CDE8C677CEDD21A1F82A3E71A32501741CB102ACFAB206FEEC8ADF5F21A359FDC96A711DD9A9D5D04547C493B744F2983E66334D6"
    "BFE564C6C12041EC87A4BB88C66CAC9BBE98FA16D10FFFC6320090B77CE0FE6383C84029C5C7359C84E1AB15CA1EAA07FF84B873A2"
    "246F6A5827BE37336E8DD6E2C805C050FF5B1A03A9BD65D66A07C8EB9BC39A1309D0FE27E430745975902906F8AF0203010001A381"
    "C53081C230090603551D1304023000301106096086480186F84201010404030205A0303306096086480186F842010D042616244F70"
    "656E53534C2047656E65726174656420436C69656E74204365727469666963617465301D0603551D0E04160414C0084B828E22FF70"
    "5ACFFA5F2110259CB6AF90F9301F0603551D23041830168014D69D66D6497CFA208D5D75692A410A7A035AA5EB300E0603551D0F01"
    "01FF0404030205E0301D0603551D250416301406082B0601050507030206082B06010505070304300D06092A864886F70D01010B05"
    "0003820101003BBD81DDA64F6EEB776930A02DE4CACA53D771567FF0BAA35A61032E72F40BA5C135D9F816321576C0E1E59A4DDF27"
    "1ABB0A70FC4156916CBDCE41859040303EB0635227DAFBD56145113FBEF78467CBA0734F3F9D92BBC84B859A2FFBCB675EDCFE03AC"
    "302654961A1DC437124A469C85A6F7784FD54C4CCE3149B8D5861E5BB5122283524A09164A7C1941581C220F7717D5FA948AF4224E"
    "ABC4732AD8C6A78AE4A1E9C32324C19819FDBFE7C4F248879FAD74DED80DD3290476ECE6237D724E97F1FBBBEE074BD015080EDBF4"
    "D8A1479892868E47AD6A8D0B8326BB3F03F2214E2369D671E93CE92B43B30B68A83B6EC9E9176E5CC5E65418D20A2A0E292C318201"
    "A33082019F020101307A3074310B300906035504061302434E310B300906035504080C02534831123010060355040A0C095469616E"
    "6F436F7265310E300C060355040B0C0545444B49493110300E06035504030C07546573745375623122302006092A864886F70D0109"
    "01161365646B6969407469616E6F636F72652E6F726702021003300B0609608648016503040202300D06092A864886F70D01010105"
    "00048201004946F471DF7754D5CB978CBE9F4AA6DA488BD221294A7B169DDB2EB1EBFADB2CFCD842734A6ACEF60439AFB42FCC9F5F"
    "80B745D57905886545A9B8D27FCD6615A34430CA7BAE139FCD7B6E4063FC1DDDC5E5EBC79B647F459D303A2BC62C4AE70F5E3657AB"
    "3867AC286D4389CB6E19988868B643BEB7E91C7C96BADB4DA23C50094D22C832598AAAA258879B853E4AB58EC9BAB6F47639A98E80"
    "2DE9383BAC11D3CD04AF7D96121586BDBF3250C8E9FFAE3269E9D05418D75B286B9A6470A1C7958423034984E314F7AB8D15F4AAE8"
    "2CF46CCC68515D80176ACBC3CAC9D8D6239BCCAFB7DBE27AE34331A1C569E812A8B56330594A7D79260A42C4FC70C36481";

LeakedTestKey::LeakedTestKey(const char* const fileName, const UByteArray & pem) : path(fileName)
{
    const std::vector<std::pair<UString, UByteArray>> leaked(1,
                                                             std::make_pair(UString("Test key, not secret"), pem));
    REQUIRE(keyDatabaseExportToFile(path.c_str(), leaked) == U_SUCCESS);
    initKeyDatabase(path.c_str());
    std::remove(path.c_str());
}

LeakedTestKey::~LeakedTestKey()
{
    initKeyDatabase(path.c_str()); // Which is gone, so that the other tests have no leaked keys
}

std::string pkcs7SignedData()
{
    return std::string("Payload of an update image signed for a test") + std::string("\x01\0\0\0\0\0\0\0", 8);
}

std::string pkcs7TestSignature(const bool withAttributes)
{
    if (withAttributes)
        return bytesOfHex(SIGNATURE_WITH_ATTRIBUTES);
    return bytesOfHex(SIGNATURE_WITHOUT_ATTRIBUTES);
}

// An element of DER, with a length of one byte below 128 and of two bytes from there on
std::string derElement(const UINT8 tag, const std::string & value)
{
    const size_t size = value.size();
    if (size < DER_LENGTH_LONG)
        return std::string(1, (char)tag) + std::string(1, (char)size) + value;
    const char length[] = { (char)(DER_LENGTH_LONG | 2), (char)(size >> 8), (char)size };
    return std::string(1, (char)tag) + std::string(length, sizeof(length)) + value;
}

// The elements one after another in the value of an element of DER, each with its tag and length
static std::vector<std::string> derChildren(const std::string & element)
{
    std::vector<std::string> children;
    size_t at = 2;
    if ((UINT8)element[1] & DER_LENGTH_LONG)
        at += (UINT8)element[1] & ~DER_LENGTH_LONG;
    while (at < element.size()) {
        const UINT8 first = (UINT8)element[at + 1];
        size_t start = 2;
        size_t size = first;
        if (first & DER_LENGTH_LONG) {
            start += first & ~DER_LENGTH_LONG;
            size = 0;
            for (size_t i = 2; i < start; i++)
                size = size << 8 | (UINT8)element[at + i];
        }
        children.push_back(element.substr(at, start + size));
        at += start + size;
    }
    return children;
}

std::string pkcs7SignatureHolding(const std::string & data, const std::string & signature)
{
    const std::vector<std::string> info = derChildren(signature);
    std::vector<std::string> parts = derChildren(derChildren(info[1])[0]);
    parts[2] = derElement(DER_TAG_SEQUENCE,
                          derElement(DER_TAG_OID, bytesOfHex("2A864886F70D010701"))
                              + derElement(DER_TAG_CONTEXT_0, derElement(DER_TAG_OCTET_STRING, data)));
    std::string signedData;
    for (size_t i = 0; i < parts.size(); i++)
        signedData += parts[i];
    return derElement(DER_TAG_SEQUENCE,
                      info[0] + derElement(DER_TAG_CONTEXT_0, derElement(DER_TAG_SEQUENCE, signedData)));
}

std::vector<ADDRESS_MAPPING_RECORD> mappingsOf(const TreeModel & model, const UModelIndex & index)
{
    std::vector<ADDRESS_MAPPING_RECORD> mappings;
    const std::vector<ItemRecord> found = model.records(index, RecordKinds::AddressMapping);
    for (size_t i = 0; i < found.size(); i++) {
        ADDRESS_MAPPING_RECORD mappingRecord = { };
        if (ByteReader(found[i].data).read(0, mappingRecord))
            mappings.push_back(mappingRecord);
    }
    return mappings;
}

size_t recoveryPathCount(const TreeModel & model, const UModelIndex & index, const UINT8 reason)
{
    size_t count = 0;
    const std::vector<ItemRecord> found = model.records(index, RecordKinds::RecoveryPath);
    for (size_t i = 0; i < found.size(); i++) {
        RECOVERY_PATH_RECORD recoveryPathRecord = { };
        if (ByteReader(found[i].data).read(0, recoveryPathRecord) && recoveryPathRecord.reason == reason)
            count++;
    }
    return count;
}

UModelIndex itemNamed(const TreeModel & model, const UString & name, const UModelIndex & index)
{
    if (index.isValid() && model.name(index) == name)
        return index;
    for (int row = 0; row < model.rowCount(index); row++) {
        const UModelIndex found = itemNamed(model, name, model.index(row, 0, index));
        if (found.isValid())
            return found;
    }
    return UModelIndex();
}

std::string acpiTable(const std::string & signature, const size_t size, const UINT8 revision,
                      const std::string & oemIds, const std::string & oemRevision, const std::string & creatorId,
                      const std::string & creatorRevision)
{
    // The length, the revision and the checksum lie between the signature and the OEM IDs
    const size_t fields =
        offsetof(EFI_ACPI_DESCRIPTION_HEADER, OemId) - offsetof(EFI_ACPI_DESCRIPTION_HEADER, Length);
    std::string table = signature + std::string(fields, '\0') + oemIds + oemRevision + creatorId + creatorRevision;
    REQUIRE(table.size() == sizeof(EFI_ACPI_DESCRIPTION_HEADER));
    table.resize(size, '\0');
    put(table, offsetof(EFI_ACPI_DESCRIPTION_HEADER, Length), size, 4);
    put(table, offsetof(EFI_ACPI_DESCRIPTION_HEADER, Revision), revision, 1);
    UINT8 sum = 0;
    for (size_t i = 0; i < table.size(); i++)
        sum = (UINT8)(sum + (UINT8)table[i]);
    put(table, offsetof(EFI_ACPI_DESCRIPTION_HEADER, Checksum), (UINT8)(0 - sum), 1);
    return table;
}

// AMD flash images

// Where the image keeps the BIOS image when it isn't in a volume, and the flags of its entry: reset image (bit 0),
// copy image (bit 1) and compressed (bit 3)
static const UINT32 COMPRESSED_BIOS_OFFSET = 0x23000;
static const UINT16 COMPRESSED_BIOS_FLAGS = 0x000B;

// A 256 KB AMD image whose BIOS directory names one BIOS image that the PSP decompresses to the destination:
// the zlib data of a volume with a file of the fixed attribute, behind a header of 100h bytes. The data is a
// file of its own, or the body of an AMD zlib GUIDed section in a volume of the image. Like a real BIOS image,
// the volume is larger than its compressed form. The BIOS directory's header holds the additional info given.
std::string amdImageWithCompressedBios(const UINT64 destination, const bool inVolume,
                                       const UINT32 biosDirectoryInfo)
{
    const UINT32 imageAddress = 0xFFFC0000;
    const UINT32 volumeOffset = 0x30000;
    const std::string innerVolume = ffsVolume(std::vector<std::string>(
        1, ffsFile(0x51, EFI_FV_FILETYPE_RAW, std::string(0x1000, 'x'), FFS_ATTRIB_FIXED)));
    const std::string payload =
        inVolume ? ffsSection(EFI_SECTION_FIRMWARE_VOLUME_IMAGE, innerVolume) : innerVolume;
    uLongf streamSize = compressBound((uLong)payload.size());
    std::string stream(streamSize, '\0');
    if (compress2(reinterpret_cast<Bytef*>(&stream[0]), &streamSize,
                  reinterpret_cast<const Bytef*>(payload.data()), (uLong)payload.size(), Z_BEST_COMPRESSION)
        != Z_OK)
        return std::string();
    stream.resize(streamSize);
    std::string bios(EFI_AMD_ZLIB_HEADER_SIZE, '\0');
    put(bios, offsetof(EFI_AMD_ZLIB_SECTION_HEADER, CompressedSize), stream.size(), 4);
    bios += stream;

    std::string image(0x40000, '\xFF');
    UINT32 biosOffset = COMPRESSED_BIOS_OFFSET;
    if (inVolume) {
        std::string guided(sizeof(EFI_GUID_DEFINED_SECTION), '\0');
        guided.replace(0, 16, std::string(EFI_GUIDED_SECTION_ZLIB_AMD.constData(), 16));
        put(guided, offsetof(EFI_GUID_DEFINED_SECTION, DataOffset), GUIDED_SECTION_DATA_OFFSET, 2);
        put(guided, offsetof(EFI_GUID_DEFINED_SECTION, Attributes), EFI_GUIDED_SECTION_PROCESSING_REQUIRED, 2);
        const std::string section = ffsSection(EFI_SECTION_GUID_DEFINED, guided + bios);
        const std::string volume =
            ffsVolume(std::vector<std::string>(1, ffsFile('R', EFI_FV_FILETYPE_FREEFORM, section)));
        image.replace(volumeOffset, volume.size(), volume);
        // The PSP reads the data from the header on: past the volume, file and section headers
        biosOffset =
            (UINT32)(volumeOffset + VOLUME_HEADER_SIZE + sizeof(EFI_FFS_FILE_HEADER) + GUIDED_SECTION_DATA_OFFSET);
    }
    else {
        image.replace(biosOffset, bios.size(), bios);
    }

    std::string entry(sizeof(AMD_BIOS_DIRECTORY_ENTRY), '\0');
    entry[offsetof(AMD_BIOS_DIRECTORY_ENTRY, Type)] = (char)AMD_BIOS_BIN;
    put(entry, offsetof(AMD_BIOS_DIRECTORY_ENTRY, Flags), COMPRESSED_BIOS_FLAGS, 2);
    put(entry, offsetof(AMD_BIOS_DIRECTORY_ENTRY, Size), bios.size(), 4);
    put(entry, offsetof(AMD_BIOS_DIRECTORY_ENTRY, AddressMode), imageAddress + biosOffset, 8);
    put(entry, offsetof(AMD_BIOS_DIRECTORY_ENTRY, Destination), destination, 8);
    placeAmdDirectories(image, std::vector<std::string>(1, entry), biosDirectoryInfo);
    return image;
}

// The header of a PSP file and its signed data, with a signature of 100h bytes. The size can be left out of the
// header, as some files do
std::string pspFileWithHeader(const std::string & signedData, const bool withMark, const bool withSize)
{
    std::string file(AMD_PSP_FILE_HEADER_SIZE, '\0');
    if (withMark)
        put(file, offsetof(AMD_PSP_FILE_HEADER, Signature), AMD_PSP_FILE_HEADER_SIGNATURE, 4);
    put(file, offsetof(AMD_PSP_FILE_HEADER, SignedSize), signedData.size(), 4);
    put(file, offsetof(AMD_PSP_FILE_HEADER, Signed), 1, 4);
    if (withSize)
        put(file, offsetof(AMD_PSP_FILE_HEADER, SizeInFlash), 0x200 + signedData.size(), 4);
    return file + signedData + std::string(0x100, '\x5A');
}

// The image below keeps its PSP file in a 4 KB block of its own behind the directories
static const UINT32 PSP_FILE_OFFSET = 0x24000;

// A 256 KB AMD image whose PSP directory names the file at 24000h as the first stage of AMD's boot loader
std::string amdImageWithPspFile(const std::string & file, const UINT32 entrySize)
{
    return amdImageWithPspFile(file, entrySize, AMD_ABL0);
}

std::string amdImageWithPspFile(const std::string & file, const UINT32 entrySize, const UINT8 type)
{
    const UINT32 imageAddress = 0xFFFC0000;
    std::string bytes(0x40000, '\xFF');
    const std::string directory =
        amdDirectory(AMD_PSP_DIRECTORY_HEADER_SIGNATURE,
                     std::vector<std::string>(1, pspEntry(type, entrySize, imageAddress + PSP_FILE_OFFSET)));
    bytes.replace(PSP_DIRECTORY_OFFSET, directory.size(), directory);
    bytes.replace(PSP_FILE_OFFSET, file.size(), file);
    put(bytes, AMD_EMBEDDED_FIRMWARE_OFFSET, AMD_EMBEDDED_FIRMWARE_SIGNATURE, 4);
    put(bytes, AMD_EMBEDDED_FIRMWARE_OFFSET + offsetof(AMD_EMBEDDED_FIRMWARE, PSP_Directory),
        imageAddress + PSP_DIRECTORY_OFFSET, 4);
    return bytes;
}

// An image of 40 MB, more than a ROM of 32 MB, and the destination of an entry that isn't copied to memory
static const size_t LARGE_AMD_IMAGE_SIZE = 0x2800000;
static const UINT64 NO_DESTINATION = 0xFFFFFFFFFFFFFFFFULL;

// A 40 MB AMD image with its structure at 20000h, its PSP directory at 21000h and a BIOS directory at 22000h
// whose entries are flash offsets, with an APCB of 1000h bytes at the offset given
std::string amdImageWithApcbAt(const UINT32 apcbOffset)
{
    std::string bytes(LARGE_AMD_IMAGE_SIZE, '\xFF');
    bytes.replace(apcbOffset, 0x1000, std::string(0x1000, 'a'));
    std::string entry(sizeof(AMD_BIOS_DIRECTORY_ENTRY), '\0');
    entry[offsetof(AMD_BIOS_DIRECTORY_ENTRY, Type)] = (char)AMD_BIOS_APCB;
    put(entry, offsetof(AMD_BIOS_DIRECTORY_ENTRY, Size), 0x1000, 4);
    put(entry, offsetof(AMD_BIOS_DIRECTORY_ENTRY, AddressMode), apcbOffset, 8);
    put(entry, offsetof(AMD_BIOS_DIRECTORY_ENTRY, Destination), NO_DESTINATION, 8);
    const std::string pspDirectory = amdDirectory(AMD_PSP_DIRECTORY_HEADER_SIGNATURE, std::vector<std::string>());
    const std::string biosDirectory =
        amdDirectory(AMD_BIOS_HEADER_SIGNATURE, std::vector<std::string>(1, entry), 1u << 29);
    bytes.replace(PSP_DIRECTORY_OFFSET, pspDirectory.size(), pspDirectory);
    bytes.replace(BIOS_DIRECTORY_OFFSET, biosDirectory.size(), biosDirectory);
    const UINT32 efs = 0x20000;
    put(bytes, efs, AMD_EMBEDDED_FIRMWARE_SIGNATURE, 4);
    // Addresses in the top window, which maps the first 16 MB of the flash
    const UINT32 window = AMD_FLASH_MAPPING_BASE;
    put(bytes, efs + offsetof(AMD_EMBEDDED_FIRMWARE, PSP_Directory), window + PSP_DIRECTORY_OFFSET, 4);
    put(bytes, efs + offsetof(AMD_EMBEDDED_FIRMWARE, BIOS1_Entry), window + BIOS_DIRECTORY_OFFSET, 4);
    return bytes;
}

// Intel ME regions and CSE partitions

// The partition table of an ME region follows the ROM bypass vector, and its entries follow its header
static const size_t FPT_ENTRIES_OFFSET = ME_ROM_BYPASS_VECTOR_SIZE + sizeof(FPT_HEADER);

// An ME region file of 2000h bytes: the ROM bypass vector given, then a partition table of one code partition,
// FTPR at 1000h and 1000h long, with a header of the length given and a checksum making its bytes add up to 0
std::string meRegionFile(const std::string & vector, const UINT8 headerLength)
{
    const size_t fpt = ME_ROM_BYPASS_VECTOR_SIZE;
    const size_t entry = FPT_ENTRIES_OFFSET;
    std::string file(0x2000, '\xFF');
    file.replace(0, fpt, vector);
    file.replace(fpt, sizeof(FPT_HEADER), std::string(sizeof(FPT_HEADER), '\0'));
    put(file, fpt + offsetof(FPT_HEADER, Signature), FPT_HEADER_SIGNATURE, 4);
    put(file, fpt + offsetof(FPT_HEADER, NumEntries), 1, 4);
    file[fpt + offsetof(FPT_HEADER, HeaderVersion)] = 0x20;
    file[fpt + offsetof(FPT_HEADER, EntryVersion)] = 0x10;
    file[fpt + offsetof(FPT_HEADER, HeaderLength)] = (char)headerLength;
    file.replace(entry, sizeof(FPT_HEADER_ENTRY), std::string(sizeof(FPT_HEADER_ENTRY), '\0'));
    file.replace(entry + offsetof(FPT_HEADER_ENTRY, Name), 4, "FTPR");
    put(file, entry + offsetof(FPT_HEADER_ENTRY, Offset), 0x1000, 4);
    put(file, entry + offsetof(FPT_HEADER_ENTRY, Size), 0x1000, 4);
    const size_t start = entry - headerLength;
    file[fpt + offsetof(FPT_HEADER, HeaderChecksum)] =
        (char)calculateChecksum8(reinterpret_cast<const UINT8*>(file.data() + start), headerLength);
    return file;
}

UINT8 rootSubtype(const std::string & file)
{
    TreeModel model;
    FfsParser parser(&model);
    const USTATUS result = parser.parse(toBytes(file));
    const UModelIndex root = model.index(0, 0);
    CHECK(ParserInvariants(&model).verify(toBytes(file)).empty());
    if (model.type(root) == Types::Region) {
        CHECK(result == U_SUCCESS);
        CHECK(countItems(model, Types::FptStore) == 1);
        CHECK(countItems(model, Types::FptPartition) == 1);
    }
    return model.type(root) == Types::Region || model.type(root) == Types::Image ? model.subtype(root) : 0;
}

// An ME 6 manifest keeps a 2048-bit key, its exponent of 4 bytes and the signature behind its header, then the
// partition's name. The manifests here are of version 6.2.50.1062
static const size_t ME6_MANIFEST_NAME_OFFSET = sizeof(CPD_MANIFEST_HEADER) + 0x100 + sizeof(UINT32) + 0x100;
static const size_t ME6_MANIFEST_SIZE = ME6_MANIFEST_NAME_OFFSET + ME_MANIFEST_NAME_AREA_SIZE;
static const UINT16 ME6_VERSION_MAJOR = 6;
static const UINT16 ME6_VERSION_BUGFIX = 50;
static const UINT16 ME6_VERSION_BUILD = 1062;

// The manifest an ME 6 or 7 code partition starts with: the header, version 6.2.50.1062, the partition name and
// 8 bytes, no module entries, then the extensions given, with the manifest's size covering them
std::string meManifest(const std::string & name, const std::string & extensions)
{
    std::string manifest(ME6_MANIFEST_SIZE, '\0');
    put(manifest, offsetof(CPD_MANIFEST_HEADER, HeaderType), ME_MANIFEST_HEADER_TYPE, 4);
    put(manifest, offsetof(CPD_MANIFEST_HEADER, HeaderLength), ME6_MANIFEST_NAME_OFFSET / 4, 4);
    put(manifest, offsetof(CPD_MANIFEST_HEADER, HeaderVersion), ME_MANIFEST_HEADER_VERSION_PKCS1, 4);
    put(manifest, offsetof(CPD_MANIFEST_HEADER, Vendor), ME_MANIFEST_VENDOR_INTEL, 4);
    manifest.replace(offsetof(CPD_MANIFEST_HEADER, HeaderId), 4, "$MN2");
    put(manifest, offsetof(CPD_MANIFEST_HEADER, VersionMajor), ME6_VERSION_MAJOR, 2);
    put(manifest, offsetof(CPD_MANIFEST_HEADER, VersionMinor), 2, 2);
    put(manifest, offsetof(CPD_MANIFEST_HEADER, VersionBugfix), ME6_VERSION_BUGFIX, 2);
    put(manifest, offsetof(CPD_MANIFEST_HEADER, VersionBuild), ME6_VERSION_BUILD, 2);
    manifest.replace(ME6_MANIFEST_NAME_OFFSET, 4, name);
    manifest += extensions;
    put(manifest, offsetof(CPD_MANIFEST_HEADER, Size), manifest.size() / 4, 4);
    return manifest;
}

// An update partition's entry naming a code partition at the offset given from the entry, with the partition's
// SHA-256 stored byte-reversed
std::string udcEntry(const std::string & name, const UINT32 offset, const std::string & partition)
{
    std::string entry(sizeof(ME_UDC_ENTRY), '\0');
    entry.replace(0, 4, "$UDC");
    put(entry, offsetof(ME_UDC_ENTRY, Length), sizeof(ME_UDC_ENTRY) / 4, 4);
    entry.replace(offsetof(ME_UDC_ENTRY, Name), 4, name);
    UINT8 hash[SHA256_HASH_SIZE];
    sha256(partition.data(), (unsigned long)partition.size(), hash);
    for (size_t i = 0; i < SHA256_HASH_SIZE; i++)
        entry[offsetof(ME_UDC_ENTRY, Hash) + i] = (char)hash[SHA256_HASH_SIZE - 1 - i];
    entry.replace(offsetof(ME_UDC_ENTRY, Name2), 4, name);
    put(entry, offsetof(ME_UDC_ENTRY, Offset), offset, 4);
    put(entry, offsetof(ME_UDC_ENTRY, Size), partition.size(), 4);
    return entry;
}

// An update partition's entry giving the glue partition's place from the entry, or offset and size 0 for none
std::string gltExtension(const UINT32 offset, const UINT32 size)
{
    std::string extension(sizeof(ME_GLT_ENTRY), '\0');
    extension.replace(0, 4, "$GLT");
    put(extension, offsetof(ME_GLT_ENTRY, Length), sizeof(ME_GLT_ENTRY) / 4, 4);
    put(extension, offsetof(ME_GLT_ENTRY, Offset), offset, 4);
    put(extension, offsetof(ME_GLT_ENTRY, Size), size, 4);
    return extension;
}

std::string mcpExtension(const UINT32 codeSize, const UINT32 manifestSize)
{
    std::string extension(sizeof(ME_MCP_EXTENSION), '\0');
    extension.replace(0, 4, "$MCP");
    put(extension, offsetof(ME_MCP_EXTENSION, Length), sizeof(ME_MCP_EXTENSION) / 4, 4);
    put(extension, offsetof(ME_MCP_EXTENSION, CodeSize), codeSize, 4);
    put(extension, offsetof(ME_MCP_EXTENSION, ManifestSize), manifestSize, 4);
    return extension;
}

// The GLUT partition of the update image below follows the update partition, FTPR and NFTP, 1000h bytes each
static const UINT32 ME6_GLUT_OFFSET = 0x3000;

// An ME 6 update image: the update partition at 0, whose entries name FTPR at 1000h and NFTP at 2000h, and
// with glue, an 800h-byte GLUT partition at 3000h
std::string me6UpdateImage(const bool glue)
{
    std::string glut;
    if (glue)
        glut = padTo("GLUT", 0x800, 'g');
    return me6UpdateImageOf(padTo(meManifest("FTPR", std::string()), 0x1000, 'f'),
                            padTo(meManifest("NFTP", std::string()), 0x1000, 'n'), glut);
}

// Such an image with the partitions given, FTPR and NFTP of 1000h bytes each, and without a glue partition when it
// is empty
std::string me6UpdateImageOf(const std::string & ftpr, const std::string & nftp, const std::string & glut)
{
    std::string glt = gltExtension(0, 0);
    if (!glut.empty()) {
        // The glue entry follows the manifest and the two entries of the code partitions
        const size_t entry = ME6_MANIFEST_SIZE + 2 * sizeof(ME_UDC_ENTRY);
        glt = gltExtension((UINT32)(ME6_GLUT_OFFSET - entry), (UINT32)glut.size());
    }
    const std::string updp =
        meManifest("UPDP", udcEntry("FTPR", 0x1000 - 0x290, ftpr) + udcEntry("NFTP", 0x2000 - 0x2D4, nftp) + glt);
    return padTo(updp, 0x1000, '\0') + ftpr + nftp + glut;
}

void putCpdChecksum(std::string & partition)
{
    const size_t entriesSize = (UINT8)partition[offsetof(CPD_REV1_HEADER, NumEntries)] * sizeof(CPD_ENTRY);
    if (partition[offsetof(CPD_REV1_HEADER, HeaderVersion)] == CPD_HEADER_VERSION_2) {
        const uInt size = (uInt)std::min(sizeof(CPD_REV2_HEADER) + entriesSize, partition.size());
        put(partition, offsetof(CPD_REV2_HEADER, Checksum), 0, 4);
        put(partition, offsetof(CPD_REV2_HEADER, Checksum),
            (UINT32)crc32(0, reinterpret_cast<const UINT8*>(partition.data()), size), 4);
        return;
    }
    const size_t place = offsetof(CPD_REV1_HEADER, HeaderChecksum);
    std::string table = partition.substr(0, sizeof(CPD_REV1_HEADER) + entriesSize);
    putChecksum8(table, place);
    partition[place] = table[place];
}

// A file holding one CSE partition: a version 2 CPD named TEST with one entry of 100h bytes at 40h, then FFh
std::string cpdFile(const UINT8 headerVersion, const UINT32 entries)
{
    std::string file(0x1000, '\xFF');
    file.replace(0, 0x40, std::string(0x40, '\0'));
    file.replace(0x00, 4, "$CPD");
    put(file, offsetof(CPD_REV2_HEADER, NumEntries), entries, 4);
    put(file, offsetof(CPD_REV2_HEADER, HeaderVersion), headerVersion, 1);
    put(file, offsetof(CPD_REV2_HEADER, EntryVersion), 1, 1);
    put(file, offsetof(CPD_REV2_HEADER, HeaderLength), sizeof(CPD_REV2_HEADER), 1);
    file.replace(offsetof(CPD_REV2_HEADER, ShortName), 4, "TEST");
    const size_t entry = sizeof(CPD_REV2_HEADER);
    file.replace(entry, 4, "data");
    put(file, entry + offsetof(CPD_ENTRY, Offset), 0x40, 4);
    put(file, entry + offsetof(CPD_ENTRY, Length), 0x100, 4);
    file.replace(0x40, 0x100, std::string(0x100, 'd'));
    putCpdChecksum(file);
    return file;
}

// A code partition of the size given, as a CPD with the header version given and a manifest only, whose extension
// of the type given holds partitionLength, after an extension of another type
std::string codePartition(const char* name, const UINT8 headerVersion, const UINT32 extensionType,
                          const UINT32 partitionLength, const size_t size)
{
    const size_t tableHeader = headerVersion == 2 ? 0x14 : 0x10;
    const size_t manifest = 0x40;
    const size_t extensions = manifest + sizeof(CPD_MANIFEST_HEADER);
    const size_t manifestSize = sizeof(CPD_MANIFEST_HEADER) + 0x10 + sizeof(CPD_EXT_PARTITION_INFO);
    std::string partition(size, 'c');
    partition.replace(0, manifest + manifestSize, std::string(manifest + manifestSize, '\0'));
    partition.replace(0, 4, "$CPD");
    put(partition, offsetof(CPD_REV1_HEADER, NumEntries), 1, 4);
    put(partition, offsetof(CPD_REV1_HEADER, HeaderVersion), headerVersion, 1);
    put(partition, offsetof(CPD_REV1_HEADER, EntryVersion), 1, 1);
    put(partition, offsetof(CPD_REV1_HEADER, HeaderLength), tableHeader, 1);
    partition.replace(offsetof(CPD_REV1_HEADER, ShortName), 4, name);
    partition.replace(tableHeader, 8, std::string(name) + ".man");
    put(partition, tableHeader + offsetof(CPD_ENTRY, Offset), manifest, 4);
    put(partition, tableHeader + offsetof(CPD_ENTRY, Length), manifestSize, 4);
    put(partition, manifest + offsetof(CPD_MANIFEST_HEADER, HeaderType), ME_MANIFEST_HEADER_TYPE, 4);
    put(partition, manifest + offsetof(CPD_MANIFEST_HEADER, HeaderLength), sizeof(CPD_MANIFEST_HEADER) / 4, 4);
    put(partition, manifest + offsetof(CPD_MANIFEST_HEADER, Vendor), ME_MANIFEST_VENDOR_INTEL, 4);
    put(partition, manifest + offsetof(CPD_MANIFEST_HEADER, Size), manifestSize / 4, 4);
    put(partition, manifest + offsetof(CPD_MANIFEST_HEADER, HeaderId), ME_MANIFEST_HEADER_ID, 4);
    put(partition, extensions + offsetof(CPD_EXT_FEATURE_PERMISSIONS, ExtensionType),
        CPD_EXT_TYPE_FEATURE_PERMISSIONS, 4);
    put(partition, extensions + offsetof(CPD_EXT_FEATURE_PERMISSIONS, ExtensionLength), 0x10, 4);
    put(partition, extensions + offsetof(CPD_EXT_FEATURE_PERMISSIONS, EntryCount), 1, 4);
    const size_t info = extensions + 0x10;
    put(partition, info + offsetof(CPD_EXT_PARTITION_INFO, ExtensionType), extensionType, 4);
    put(partition, info + offsetof(CPD_EXT_PARTITION_INFO, ExtensionLength), sizeof(CPD_EXT_PARTITION_INFO), 4);
    partition.replace(info + offsetof(CPD_EXT_PARTITION_INFO, PartitionName), 4, name);
    put(partition, info + offsetof(CPD_EXT_PARTITION_INFO, PartitionLength), partitionLength, 4);
    putCpdChecksum(partition);
    return partition;
}

// The size of FTPR in the ME update file below, which ends at 1F40h, short of the region file's 2000h bytes
static const UINT32 ME_UPDATE_FTPR_SIZE = 0xF40;

// An ME update file whose only listed partition ends at 1F40h, with the bytes given behind it
std::string meUpdateFileWith(const std::string & unlisted)
{
    std::string file = meRegionFile(std::string(0x10, '\xFF'), 0x20);
    put(file, FPT_ENTRIES_OFFSET + offsetof(FPT_HEADER_ENTRY, Size), ME_UPDATE_FTPR_SIZE, 4);
    return file.substr(0, 0x1000 + ME_UPDATE_FTPR_SIZE) + unlisted;
}

// The name, offset and size of each item in an ME region file's root
std::vector<std::string> regionItems(const std::string & file, TreeModel & model)
{
    FfsParser parser(&model);
    CHECK(parser.parse(toBytes(file)) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(toBytes(file)).empty());
    const UModelIndex root = model.index(0, 0);
    REQUIRE(model.type(root) == Types::Region);
    std::vector<std::string> items;
    for (int row = 0; row < model.rowCount(root); row++) {
        const UModelIndex item = model.index(row, 0, root);
        items.push_back(str(model.name(item) + usprintf(" %Xh %Xh", model.offset(item), model.fullSize(item))));
    }
    return items;
}

void putBpdtChecksum(std::string & data, const size_t table)
{
    // The checksum covers all but the signature
    const size_t covered = offsetof(BPDT_HEADER, Signature) + 4;
    const size_t entries = (UINT8)data[table + offsetof(BPDT_HEADER, NumEntries)];
    const uInt size = (uInt)(sizeof(BPDT_HEADER) + entries * sizeof(BPDT_ENTRY) - covered);
    put(data, table + offsetof(BPDT_HEADER, Checksum), 0, 4);
    put(data, table + offsetof(BPDT_HEADER, Checksum),
        (UINT32)crc32(0, reinterpret_cast<const UINT8*>(data.data()) + table + covered, size), 4);
}

// A BPDT with one entry, for a code partition of the size given at 1000h
std::string bpdtPartition(const std::string & partition)
{
    std::string data(0x1000, '\xFF');
    data.replace(0, sizeof(BPDT_HEADER) + sizeof(BPDT_ENTRY),
                 std::string(sizeof(BPDT_HEADER) + sizeof(BPDT_ENTRY), '\0'));
    put(data, offsetof(BPDT_HEADER, Signature), BPDT_GREEN_SIGNATURE, 4);
    put(data, offsetof(BPDT_HEADER, NumEntries), 1, 2);
    put(data, offsetof(BPDT_HEADER, HeaderVersion), BPDT_HEADER_VERSION_2, 1);
    const size_t entry = sizeof(BPDT_HEADER);
    put(data, entry + offsetof(BPDT_ENTRY, Type), BPDT_ENTRY_TYPE_NFTP, 4);
    put(data, entry + offsetof(BPDT_ENTRY, Offset), 0x1000, 4);
    put(data, entry + offsetof(BPDT_ENTRY, Size), partition.size(), 4);
    putBpdtChecksum(data, 0);
    return data + partition;
}

// The ME region of the image below takes the 4 KB blocks 1 to this one, and the BIOS region the two behind it.
// RSTR lies at F80h from the data partition and is 18h bytes long
static const UINT16 IFWI_ME_LAST_BLOCK = 5;
static const UINT32 IFWI_RSTR_OFFSET = 0xF80;
static const UINT32 IFWI_RSTR_SIZE = 0x18;

// An Intel image whose ME region at 1000h is an IFWI 1.7 layout with the flags given. Its data partition starts
// with a partition table of two entries, FTPR at 2000h and RSTR behind the table, and has a copy of the table
// 1000h behind it when asked for
std::string ifwi17Image(const UINT8 flags, const bool copy)
{
    std::string region(IFWI_ME_LAST_BLOCK * 0x1000, '\xFF');
    region.replace(0, 0x1000, std::string(0x1000, '\0'));
    put(region, offsetof(IFWI_17_LAYOUT_HEADER, HeaderSize), sizeof(IFWI_17_LAYOUT_HEADER) - 0x10, 2);
    put(region, offsetof(IFWI_17_LAYOUT_HEADER, Flags), flags, 1);
    put(region, offsetof(IFWI_17_LAYOUT_HEADER, DataPartition.Offset), 0x1000, 4);
    put(region, offsetof(IFWI_17_LAYOUT_HEADER, DataPartition.Size), 0x4000, 4);
    // The checksum covers all behind the ROM bypass vector
    put(region, offsetof(IFWI_17_LAYOUT_HEADER, Checksum),
        (UINT32)crc32(0, reinterpret_cast<const UINT8*>(region.data()) + 0x10,
                      sizeof(IFWI_17_LAYOUT_HEADER) - 0x10),
        4);
    std::string table = meRegionFile(std::string(0x10, '\xFF'), 0x20).substr(0x10, 0x40);
    put(table, offsetof(FPT_HEADER, NumEntries), 2, 4);
    put(table, sizeof(FPT_HEADER) + offsetof(FPT_HEADER_ENTRY, Offset), 0x2000, 4);
    table += table.substr(0x20);
    table.replace(0x40, 4, "RSTR");
    const size_t rstr = sizeof(FPT_HEADER) + sizeof(FPT_HEADER_ENTRY);
    put(table, rstr + offsetof(FPT_HEADER_ENTRY, Offset), IFWI_RSTR_OFFSET, 4);
    put(table, rstr + offsetof(FPT_HEADER_ENTRY, Size), IFWI_RSTR_SIZE, 4);
    region.replace(0x1000, table.size(), table);
    if (copy)
        region.replace(0x2000, table.size(), table);
    // FTPR, at its offset from the data partition
    region.replace(0x1000 + 0x2000, 0x1000, std::string(0x1000, 'f'));
    std::vector<std::vector<UINT16>> regions;
    regions.push_back(::region(Subtypes::BiosRegion, IFWI_ME_LAST_BLOCK + 1, IFWI_ME_LAST_BLOCK + 2));
    regions.push_back(::region(Subtypes::MeRegion, 1, IFWI_ME_LAST_BLOCK));
    return intelDescriptor(regions) + region + ffsVolume(std::vector<std::string>(), 0x2000);
}

// A CSE module in its LZMA layout, 13 bytes of LZMA header and three zero bytes before the stream, and the 300h
// bytes it unpacks to: 32 numbered lines, then zeros
static const char compressedCseModule[] =
    "\x36\x00\x00\x01\x00\x00\x03\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x21\x94\xC5\x04\x68\x1A\xD6"
    "\x47\x5B\x4A\x1D\x43\x0E\xFA\x10\x46\xD8\xDF\x6E\x33\x32\x83\x3C\x9F\xC4\xDE\xF0\x21\x5A\xDE\x03"
    "\x12\x15\xE1\x93\xD6\xF3\x04\xE6\xCB\x70\x39\xA8\x70\xAC\x80\x1F\xF7\xB4\xBE\x8C\xD8\xD2\xD5\xCC"
    "\x46\x79\x24\x8F\x7A\xB3\x67\x3C\xD9\xFB\x24\xBA\x28\xD5\x58\x84\xAB\x3E\xE5\xCD\x37\xE6\xA6\xE6"
    "\xC4\x73\x8A\xA5\x47\x2A\x2C\x77\x99\x7E\x53\xD4\x91\xFE\x11\x9F\xFF\xF3\x45\x9C\x00";

std::string cseModule()
{
    return std::string(compressedCseModule, sizeof(compressedCseModule) - 1);
}

// The size the CSE module above unpacks to
static const size_t CSE_MODULE_UNPACKED_SIZE = 0x300;

std::string unpackedCseModule()
{
    std::string data;
    for (UINT32 i = 0; i < 32; i++)
        data += str(usprintf("CSE module line %02u\n", i));
    return padTo(data, CSE_MODULE_UNPACKED_SIZE, '\0');
}

// A hash of the size given, in the reversed byte order module metadata keeps it in
std::string reversedHash(const std::string & data, const size_t size)
{
    UINT8 hash[SHA384_HASH_SIZE];
    if (size == SHA256_HASH_SIZE)
        sha256(data.data(), (unsigned long)data.size(), hash);
    else
        sha384(data.data(), (unsigned long)data.size(), hash);
    const std::string ordered(reinterpret_cast<const char*>(hash), size);
    return std::string(ordered.rbegin(), ordered.rend());
}

// The manifest of a CSE module file lies at 60h, behind the CPD's header and entries
static const size_t CSE_FILE_MANIFEST = 0x60;

// A file holding one CSE partition of a manifest, the metadata of a module and the module itself at 200h. The
// metadata holds the module attributes given, with an uncompressed size of 300h
std::string cseModuleFile(const std::string & module, const UINT8 compression, const UINT8 encryption,
                          const std::string & hash)
{
    const char* const names[] = { "TEST.man", "kernel.met", "kernel" };
    const size_t offsets[] = { CSE_FILE_MANIFEST, 0x100, 0x200 };
    const size_t sizes[] = { sizeof(CPD_MANIFEST_HEADER), sizeof(CPD_EXT_MODULE_ATTRIBUTES) + hash.size(),
                             module.size() };
    const size_t count = sizeof(names) / sizeof(names[0]);
    std::string file(0x1000, '\xFF');
    file.replace(0, 0x200, std::string(0x200, '\0'));
    file.replace(0x00, 4, "$CPD");
    put(file, offsetof(CPD_REV2_HEADER, NumEntries), count, 4);
    put(file, offsetof(CPD_REV2_HEADER, HeaderVersion), CPD_HEADER_VERSION_2, 1);
    put(file, offsetof(CPD_REV2_HEADER, EntryVersion), 1, 1);
    put(file, offsetof(CPD_REV2_HEADER, HeaderLength), sizeof(CPD_REV2_HEADER), 1);
    file.replace(offsetof(CPD_REV2_HEADER, ShortName), 4, "TEST");
    for (size_t i = 0; i < count; i++) {
        const size_t entry = sizeof(CPD_REV2_HEADER) + sizeof(CPD_ENTRY) * i;
        file.replace(entry, std::string(names[i]).size(), names[i]);
        put(file, entry + offsetof(CPD_ENTRY, Offset), offsets[i], 4);
        put(file, entry + offsetof(CPD_ENTRY, Length), sizes[i], 4);
    }
    put(file, CSE_FILE_MANIFEST + offsetof(CPD_MANIFEST_HEADER, HeaderLength), sizeof(CPD_MANIFEST_HEADER) / 4, 4);
    put(file, CSE_FILE_MANIFEST + offsetof(CPD_MANIFEST_HEADER, HeaderId), ME_MANIFEST_HEADER_ID, 4);
    put(file, 0x100 + offsetof(CPD_EXT_MODULE_ATTRIBUTES, ExtensionType), CPD_EXT_TYPE_MODULE_ATTRIBUTES, 4);
    put(file, 0x100 + offsetof(CPD_EXT_MODULE_ATTRIBUTES, ExtensionLength), sizes[1], 4);
    put(file, 0x100 + offsetof(CPD_EXT_MODULE_ATTRIBUTES, CompressionType), compression, 1);
    put(file, 0x100 + offsetof(CPD_EXT_MODULE_ATTRIBUTES, Encryption), encryption, 1);
    put(file, 0x100 + offsetof(CPD_EXT_MODULE_ATTRIBUTES, UncompressedSize), CSE_MODULE_UNPACKED_SIZE, 4);
    put(file, 0x100 + offsetof(CPD_EXT_MODULE_ATTRIBUTES, CompressedSize), module.size(), 4);
    file.replace(0x100 + sizeof(CPD_EXT_MODULE_ATTRIBUTES), hash.size(), hash);
    file.replace(0x200, module.size(), module);
    putCpdChecksum(file);
    return file;
}

// Parses such a file and returns the module's item and the messages
UModelIndex parseCseModule(const std::string & file, TreeModel & model, std::vector<std::string> & messages)
{
    const UByteArray image = toBytes(file);
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    const std::vector<Message> found = parser.getMessages();
    for (size_t i = 0; i < found.size(); i++)
        messages.push_back(str(found[i].text));
    const UModelIndex root = model.index(0, 0);
    for (int row = 0; row < model.rowCount(root); row++) {
        const UModelIndex item = model.index(row, 0, root);
        if (model.subtype(item) == Subtypes::CodeCpdPartition)
            return item;
    }
    return UModelIndex();
}

// Fields of the module entries here that the parser only shows: where the module runs, the bits of its flags
// other than the compression, and the first of the unknown dwords at the end
static const UINT32 ME_MODULE_MEMORY_ADDRESS = 0x20040000;
static const UINT32 ME_MODULE_MEMORY_SIZE = 0x1234;
static const UINT32 ME_MODULE_ENTRY_POINT = 0x20041000;
static const UINT32 ME_MODULE_OTHER_FLAGS = 0x3C006;
static const UINT32 ME_MODULE_UNKNOWN = 3;

// An entry of an ME 6 to 10 manifest describing a module, whose flags hold its compression in bits 4 to 6
std::string meModuleEntry(const std::string & name, const std::string & unpacked, const UINT32 offset,
                          const size_t packedSize, const UINT8 compression, const size_t entrySize)
{
    std::string entry(entrySize, '\0');
    entry.replace(0x00, 4, "$MME");
    entry.replace(offsetof(ME_MODULE_ENTRY, Name), name.size(), name);
    entry.replace(offsetof(ME_MODULE_ENTRY, Hash), SHA256_HASH_SIZE, reversedHash(unpacked, SHA256_HASH_SIZE));
    put(entry, offsetof(ME_MODULE_ENTRY, MemoryAddress), ME_MODULE_MEMORY_ADDRESS, 4);
    put(entry, offsetof(ME_MODULE_ENTRY, Offset), offset, 4);
    put(entry, offsetof(ME_MODULE_ENTRY, CodeSize), unpacked.size(), 4);
    put(entry, offsetof(ME_MODULE_ENTRY, PackedSize), packedSize, 4);
    put(entry, offsetof(ME_MODULE_ENTRY, MemorySize), ME_MODULE_MEMORY_SIZE, 4);
    put(entry, offsetof(ME_MODULE_ENTRY, EntryPoint), ME_MODULE_ENTRY_POINT, 4);
    put(entry, offsetof(ME_MODULE_ENTRY, Flags), ME_MODULE_OTHER_FLAGS | compression << 4, 4);
    put(entry, offsetof(ME_MODULE_ENTRY, Unknown2), ME_MODULE_UNKNOWN, 4);
    return entry;
}

// The places of the modules in the code partition below, the 13 bytes of LZMA header that a CSE module's LZMA
// stream starts with, and the 3 zero bytes that follow them in TXE
static const UINT32 ME_CODE_HUFFMAN_OFFSET = 0x600;
static const UINT32 ME_CODE_LZMA_OFFSET = 0x750;
static const UINT32 ME_CODE_STORED_OFFSET = 0x900;
static const size_t CSE_LZMA_HEADER_SIZE = 13;
static const size_t CSE_LZMA_GAP_SIZE = 3;
// The versions extension of the partition has room for three entries, of which it uses two. The version of MDMV
// and of the partition is 1.1, its major and minor in the high and low 16 bits
static const size_t ME_VERSIONS_SIZE = sizeof(ME_UPV_EXTENSION) + 3 * sizeof(ME_UPV_ENTRY);
static const UINT32 ME_MDMV_VERSION = 0x10001;
static const UINT32 ME_PARTITION_VERSION = 0x10001;
// The memory address of the first chunk, which is ME_MODULE_MEMORY_ADDRESS but for the top 4 bits
static const UINT32 ME_CHUNK_MEMORY_ADDRESS = 0x10040000;
static const size_t ME6_LONGEST_CODEWORD = 19;

// 400h bytes packed with the codes of ME 6 for code or for data: the longest codeword for code, or a letter eight
// times for data, and one of the shortest for the rest, which stands for 8 bytes
std::string me6Chunk(const bool isData)
{
    const std::string shortest = "1111111";
    const size_t count = 127;
    if (isData)
        return packBits(repeated("1111101", 8) + repeated(shortest, count));
    return packBits(std::string(ME6_LONGEST_CODEWORD, '0') + "1111110" + repeated(shortest, count));
}

std::string unpackedMe6Chunk(const bool isData)
{
    if (isData)
        return padTo("pppppppp", ME_CHUNK_SIZE, '\0');
    std::string unpacked("\x2A\x20\x80\x0F\x01\x00\x02\xD1", 8);
    while (unpacked.size() < ME_CHUNK_SIZE)
        unpacked += "\x0A\x24\xC0\x36\x04\x14\x1B\x34";
    return unpacked;
}

// An entry of a chunk table
UINT32 meChunkEntry(const UINT32 kind, const size_t place)
{
    return kind << ME_CHUNK_KIND_SHIFT | (UINT32)place;
}

// A table of chunks of 400h bytes, whose first one belongs to memory address 10040000h
std::string meChunkTable(const std::string & signature, const std::vector<UINT32> & entries,
                         const size_t dataOffset, const size_t dataSize)
{
    std::string table(sizeof(ME_CHUNK_TABLE_HEADER) + entries.size() * sizeof(UINT32), '\0');
    table.replace(0, 4, signature);
    put(table, offsetof(ME_CHUNK_TABLE_HEADER, Count), entries.size(), 4);
    put(table, offsetof(ME_CHUNK_TABLE_HEADER, MemoryAddress), ME_CHUNK_MEMORY_ADDRESS, 4);
    put(table, offsetof(ME_CHUNK_TABLE_HEADER, DataSize), dataSize, 4);
    put(table, offsetof(ME_CHUNK_TABLE_HEADER, DataOffset), dataOffset, 4);
    put(table, offsetof(ME_CHUNK_TABLE_HEADER, ChunkSize), ME_CHUNK_SIZE, 4);
    const std::string chipset = "PCH A0";
    table.replace(offsetof(ME_CHUNK_TABLE_HEADER, Chipset), chipset.size(), chipset);
    for (size_t i = 0; i < entries.size(); i++)
        put(table, sizeof(ME_CHUNK_TABLE_HEADER) + i * sizeof(UINT32), entries[i], 4);
    return table;
}

// The code partition of meRegionFile with the modules of ME 6 to 10: two Huffman ones with their chunk table at
// 600h and data at 650h, an LZMA one at 750h and a stored one at 900h. The first Huffman one, BUP, is a chunk of
// code. The other, KERNEL, is a chunk of data and an empty one. In TXE, entries are longer, LZMA streams have
// three more zero bytes, and no module is a Huffman one
std::string meCodePartition(const bool txe)
{
    const size_t entrySize = txe ? 0x80 : 0x60;
    const std::string stored(0x80, 's');
    std::string lzma = cseModule();
    if (!txe)
        lzma.erase(CSE_LZMA_HEADER_SIZE, CSE_LZMA_GAP_SIZE);
    std::string entries;
    if (!txe) {
        entries += meModuleEntry("BUP", unpackedMe6Chunk(false), ME_CODE_HUFFMAN_OFFSET, 0x80, 1, entrySize);
        entries += meModuleEntry("KERNEL", unpackedMe6Chunk(true), ME_CODE_HUFFMAN_OFFSET, 0x80, 1, entrySize);
        put(entries, entrySize + offsetof(ME_MODULE_ENTRY, MemoryAddress),
            ME_MODULE_MEMORY_ADDRESS + ME_CHUNK_SIZE, 4);
        put(entries, entrySize + offsetof(ME_MODULE_ENTRY, CodeSize), 2 * ME_CHUNK_SIZE, 4);
    }
    entries += meModuleEntry("HOSTCOMM", unpackedCseModule(), ME_CODE_LZMA_OFFSET, lzma.size(), 2, entrySize);
    entries += meModuleEntry("TDT", stored, ME_CODE_STORED_OFFSET, 0, 0, entrySize);
    const UINT32 count = (UINT32)(entries.size() / entrySize);

    std::string versions(ME_VERSIONS_SIZE, '\0');
    versions.replace(0, 4, "$UPV");
    put(versions, offsetof(ME_UPV_EXTENSION, Length), ME_VERSIONS_SIZE / 4, 4);
    put(versions, offsetof(ME_UPV_EXTENSION, Count), 2, 4);
    const size_t locl = sizeof(ME_UPV_EXTENSION);
    versions.replace(locl + offsetof(ME_UPV_ENTRY, Name), 4, "LOCL");
    put(versions, locl + offsetof(ME_UPV_ENTRY, Version), 1, 4);
    const size_t mdmv = locl + sizeof(ME_UPV_ENTRY);
    versions.replace(mdmv + offsetof(ME_UPV_ENTRY, Name), 4, "MDMV");
    put(versions, mdmv + offsetof(ME_UPV_ENTRY, Version), ME_MDMV_VERSION, 4);
    std::string sizes = mcpExtension(0, 0) + std::string(sizeof(ME_MCP_EXTENSION_VERSION), '\0');
    put(sizes, offsetof(ME_MCP_EXTENSION, Length), sizes.size() / 4, 4);
    const size_t sizesOffset = ME6_MANIFEST_SIZE + entries.size() + entrySize;
    std::string partition = meManifest("FTPR", entries + std::string(entrySize, '\xFF') + sizes + versions);
    const size_t manifestSize = partition.size();
    put(partition, 0x20, count, 4);

    partition.resize(0x1000, '\xFF');
    if (!txe) {
        // The table with the entries of its four chunks, and the packed data behind it at 650h
        const std::string code = me6Chunk(false);
        const size_t place = 0x1000 + ME_CODE_HUFFMAN_OFFSET + sizeof(ME_CHUNK_TABLE_HEADER) + 4 * sizeof(UINT32);
        const UINT32 empty = meChunkEntry(ME_CHUNK_EMPTY, 0);
        const std::string table = meChunkTable(
            "LLUT",
            { meChunkEntry(ME_CHUNK_CODE, place), meChunkEntry(ME_CHUNK_DATA, place + code.size()), empty, empty },
            place, 0x100);
        partition.replace(ME_CODE_HUFFMAN_OFFSET, table.size() + 0x100,
                          table + padTo(code + me6Chunk(true), 0x100, 'h'));
    }
    partition.replace(ME_CODE_LZMA_OFFSET, lzma.size(), lzma);
    partition.replace(ME_CODE_STORED_OFFSET, stored.size(), stored);

    put(partition, sizesOffset + offsetof(ME_MCP_EXTENSION, CodeSize), 0x1000 - manifestSize, 4);
    put(partition, sizesOffset + offsetof(ME_MCP_EXTENSION, ManifestSize), manifestSize, 4);
    put(partition, sizesOffset + offsetof(ME_MCP_EXTENSION, PartitionOffset), 0x1000, 4);
    const std::string hash = reversedHash(partition.substr(manifestSize), SHA256_HASH_SIZE);
    partition.replace(sizesOffset + offsetof(ME_MCP_EXTENSION, CodeHash), hash.size(),
                      std::string(hash.rbegin(), hash.rend()));
    const size_t version = sizesOffset + sizeof(ME_MCP_EXTENSION);
    put(partition, version + offsetof(ME_MCP_EXTENSION_VERSION, PartitionVersion), ME_PARTITION_VERSION, 4);
    return partition;
}

size_t itemsWithLimit(const std::string & image, const size_t limit)
{
    const UByteArray bytes = toBytes(image);
    TreeModel model;
    ParserContext context(&model);
    context.reset(bytes);
    context.maxItems = limit;
    UModelIndex root;
    REQUIRE(parseImage(context, bytes, 0, UModelIndex(), root) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(bytes).empty());
    return model.itemCount();
}

// Parses an ME region with that partition and returns the partition's item and the messages
UModelIndex parseMeCodePartition(const std::string & partition, TreeModel & model,
                                 std::vector<std::string> & messages)
{
    std::string file = meRegionFile(std::string(0x10, '\xFF'), 0x20);
    file.replace(0x1000, 0x1000, partition);
    const UByteArray image = toBytes(file);
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    const std::vector<Message> found = parser.getMessages();
    for (size_t i = 0; i < found.size(); i++)
        messages.push_back(str(found[i].text));
    const std::vector<UModelIndex> items = childrenOf(model, model.index(0, 0));
    for (size_t i = 0; i < items.size(); i++) {
        if (model.type(items[i]) == Types::FptPartition)
            return items[i];
    }
    return UModelIndex();
}

// The name, offset and size of each child of an item
std::vector<std::string> childItems(const TreeModel & model, const UModelIndex & index)
{
    std::vector<std::string> items;
    const std::vector<UModelIndex> children = childrenOf(model, index);
    for (size_t i = 0; i < children.size(); i++)
        items.push_back(
            str(model.name(children[i])
                + usprintf(" %Xh %Xh", model.offset(children[i]), (UINT32)model.fullSize(children[i]))));
    return items;
}

// Huffman codewords, given as digits, as bytes with the highest bit first
std::string packBits(const std::string & bits)
{
    std::string packed(ALIGN8(bits.size()) / 8, '\0');
    for (size_t i = 0; i < bits.size(); i++) {
        if (bits[i] == '1')
            packed[i / 8] = (char)(packed[i / 8] | 0x80 >> (i % 8));
    }
    return packed;
}

std::string repeated(const std::string & codeword, const size_t count)
{
    std::string bits;
    for (size_t i = 0; i < count; i++)
        bits += codeword;
    return bits;
}

// The length of the longest codewords of the codes of ME 12 and ME 11, and how many of the codeword 1111111,
// which stands for zero bytes in both, follow them
static const size_t ME12_LONGEST_CODEWORD = 17;
static const size_t ME11_LONGEST_CODEWORD = 15;
static const size_t ME12_ZERO_CODEWORDS = 1361;
static const size_t ME11_ZERO_CODEWORDS = 1022;
// An entry of a Huffman module's table of pages: the page's offset in the low 25 bits, and above them whether
// it is packed as code or as data
static const UINT32 HUFFMAN_PAGE_KIND_SHIFT = 25;
static const UINT32 HUFFMAN_CODE_PAGE = 0x20;
static const UINT32 HUFFMAN_DATA_PAGE = 0x60;

// A Huffman module of two 1000h-byte pages, the first packed as code and the second as data, with the codes of
// ME 11 or ME 12: some symbols, among them those of the longest codewords, then zeros
std::string huffmanModule(const bool me11)
{
    const std::string longest(ME12_LONGEST_CODEWORD, '0');
    const std::string zeros = repeated("1111111", ME12_ZERO_CODEWORDS);
    std::string code = longest + std::string(16, '0') + "1" + "1111101" + zeros + "10101111";
    std::string data = longest + std::string(16, '0') + "1" + "1111101" + zeros + "011100010";
    if (me11) {
        const std::string longest11(ME11_LONGEST_CODEWORD, '0');
        const std::string zeros11 = repeated("1111111", ME11_ZERO_CODEWORDS);
        code = longest11 + "1111101" + zeros11 + "1111110";
        data = longest11 + "1111100" + zeros11 + "1111110";
    }
    const std::string codePage = packBits(code);
    std::string table(8, '\0');
    put(table, 0, HUFFMAN_CODE_PAGE << HUFFMAN_PAGE_KIND_SHIFT, 4);
    put(table, 4, (HUFFMAN_DATA_PAGE << HUFFMAN_PAGE_KIND_SHIFT) + codePage.size(), 4);
    return table + codePage + packBits(data);
}

std::string unpackedHuffmanModule(const bool me11)
{
    const std::string code =
        me11 ? std::string("\xFF\xFF\x42\xFF\xFF", 5) : std::string("\0\0\0\0\0\0\0\0\x00\xE8\xD7\x04", 12);
    const std::string data =
        me11 ? std::string("\x00\x00\x44\xFF\xFF", 5) : std::string("\0\0\0\x01\0\0\0\x02\x00\x8B\x5D\x04", 12);
    return padTo(code, 0x1000, '\0') + padTo(data, 0x1000, '\0');
}

// The bit of a CPD entry's offset that marks a Huffman-packed module, above the 25 bits of the offset
static const UINT32 CPD_ENTRY_HUFFMAN_SHIFT = 25;

// A CSE partition file of the version given, holding a Huffman module with the codes of ME 11 or ME 12 that
// unpacks to the size given. Without metadata, its item runs past its data into FFh bytes
std::string cseHuffmanFile(const std::string & module, const bool me11, const UINT16 major, const UINT16 minor,
                           const bool metadata, const UINT32 size, const UINT8 encryption)
{
    const std::string hash = reversedHash(unpackedHuffmanModule(me11), SHA256_HASH_SIZE);
    std::string file = cseModuleFile(module, CPD_EXT_MODULE_COMPRESSION_TYPE_HUFFMAN, encryption, hash)
        + std::string(0x2000, '\xFF');
    put(file, CSE_FILE_MANIFEST + offsetof(CPD_MANIFEST_HEADER, VersionMajor), major, 2);
    put(file, CSE_FILE_MANIFEST + offsetof(CPD_MANIFEST_HEADER, VersionMinor), minor, 2);
    put(file, 0x100 + offsetof(CPD_EXT_MODULE_ATTRIBUTES, UncompressedSize), size, 4);
    // The entry of the module, the third, marks it as Huffman-packed
    const size_t entry = sizeof(CPD_REV2_HEADER) + 2 * sizeof(CPD_ENTRY);
    put(file, entry + offsetof(CPD_ENTRY, Offset), 0x200 | 1U << CPD_ENTRY_HUFFMAN_SHIFT, 4);
    put(file, entry + offsetof(CPD_ENTRY, Length), size, 4);
    if (!metadata)
        put(file, sizeof(CPD_REV2_HEADER) + sizeof(CPD_ENTRY) + offsetof(CPD_ENTRY, Offset), 0, 4);
    putCpdChecksum(file);
    return file;
}

// The body of the large file in the middle of the OBB volume below
static const size_t OBB_LARGE_FILE_SIZE = 0x1800;

// An OBB partition of 5000h bytes: volumes named IBBR at 1000h, OBB at 1800h and NvStorage at 4800h. The files of
// the second one lie at 48h, 460h and 1C78h
std::string obbPartition()
{
    const char* names[] = { "IBBR", "OBB", "NvStorage" };
    const UINT32 offsets[] = { 0x1000, 0x1800, 0x4800 };
    const UINT32 sizes[] = { 0x800, 0x3000, 0x800 };
    const size_t count = sizeof(names) / sizeof(names[0]);
    std::vector<std::string> files;
    files.push_back(ffsFile('A', EFI_FV_FILETYPE_RAW, std::string(0x400, 'a')));
    files.push_back(ffsFile('B', EFI_FV_FILETYPE_RAW, std::string(OBB_LARGE_FILE_SIZE, 'b')));
    files.push_back(ffsFile('C', EFI_FV_FILETYPE_RAW, std::string(0x400, 'c')));

    std::string partition(0x1000, '\xFF');
    const size_t tableSize = sizeof(CPD_REV1_HEADER) + sizeof(CPD_ENTRY) * count;
    partition.replace(0, tableSize, std::string(tableSize, '\0'));
    partition.replace(0x00, 4, "$CPD");
    put(partition, offsetof(CPD_REV1_HEADER, NumEntries), count, 4);
    put(partition, offsetof(CPD_REV1_HEADER, HeaderVersion), CPD_HEADER_VERSION_1, 1);
    put(partition, offsetof(CPD_REV1_HEADER, EntryVersion), 1, 1);
    put(partition, offsetof(CPD_REV1_HEADER, HeaderLength), sizeof(CPD_REV1_HEADER), 1);
    partition.replace(offsetof(CPD_REV1_HEADER, ShortName), 4, "OBBP");
    for (size_t i = 0; i < count; i++) {
        const size_t entry = sizeof(CPD_REV1_HEADER) + sizeof(CPD_ENTRY) * i;
        partition.replace(entry, strlen(names[i]), names[i]);
        put(partition, entry + offsetof(CPD_ENTRY, Offset), offsets[i], 4);
        put(partition, entry + offsetof(CPD_ENTRY, Length), sizes[i], 4);
        std::vector<std::string> volumeFiles(1, files[i]);
        if (i == 1)
            volumeFiles = files;
        partition += ffsVolume(volumeFiles, sizes[i]);
    }
    putCpdChecksum(partition);
    return partition;
}

// The version of the $IMD records here, 5.9.69.0
// The product of the primes 2^k - 1 with k = 1279, 607, 107, 31, 19 and 5
static const char WEAK_KEY_MODULUS[] =
    "F7FFE0FE10003DFFFFFFFFFFFFE10003E03DFFF83FFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFF"
    "FFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFE10003E03DFFF840000000000003DFFF83F84000F"
    "7FFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFF"
    "FFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFE10003E03DFFF840000000000003DFFF83F84000F800000000000000000000000"
    "0000000000000000000000000000000000000000000000000000000000000000000000000000000000000003DFFF83F8"
    "4000F7FFFFFFFFFFFF84000F80F7FFE1";

static const char WEAK_KEY_EXPONENT[] =
    "0000000001970AAFB6160B9B64D0F74A1FBC40425F7DDB6DD34D1861A28A0C30DF7DDB6DD34D1861A28A0C30DF7DDB6D"
    "D34D1861A28A0C30DF7DDB6DD34D1861A28A0C30DF7DDB6DD34D1861A28A0C30D921B0AEFAF4E9F40F462F08608CDA64"
    "5555AAAA5555AAAA5555AAAA5555AAAA5555AAAA5555AAAA5555AAAA5555AAAA5555AAAA5555AAAA5555AAAA5555AAAA"
    "5555AAAA5555AAAA5555AAAA5555AAAA5555AAAA4EF97FEB7CFD7C3CC211CD81D664A9A0D75E3CF308214923CB2D79E6"
    "D75E3CF308214923CB2D79E6D75E3CF308214923CB2D79E6D75E3CF308214923CB2D79E6D75E3CF308214923CB2D79E6"
    "F0CEE7EE698202DA183CEE88D3224119";

std::string weakTestKey()
{
    return bytesOfHex(WEAK_KEY_MODULUS);
}

std::string weakKeySignature(const UINT16 algorithm, const std::string & hash)
{
    const char* const names[] = { "3021300906052B0E03021A05000414",           // SHA-1
                                  "3031300D060960864801650304020105000420" }; // SHA-256
    const size_t kind = algorithm == TCG_HASH_ALGORITHM_ID_SHA1 ? 0 : 1;
    const std::string end = std::string(1, '\0') + bytesOfHex(names[kind]) + hash;
    const std::string key = weakTestKey();
    const std::string exponent = bytesOfHex(WEAK_KEY_EXPONENT);
    const UINT32 size = (UINT32)key.size();
    const std::string message = std::string("\x00\x01", 2) + std::string(size - 2 - end.size(), '\xFF') + end;

    modular_modulus modulus;
    modular_number number;
    modular_number power;
    modular_set_modulus(&modulus, reinterpret_cast<const UINT8*>(key.data()), size);
    modular_from_bytes(&number, reinterpret_cast<const UINT8*>(message.data()), size);
    modular_from_bytes(&power, reinterpret_cast<const UINT8*>(exponent.data()), size);
    modular_enter(&number, &number, &modulus);
    modular_number result;
    modular_power(&result, &number, &power, size / 4, &modulus);
    modular_leave(&result, &result, &modulus);
    std::vector<UINT8> bytes(size);
    modular_to_bytes(bytes.data(), size, &result);
    return std::string(bytes.begin(), bytes.end());
}

std::string hpBootVolume(const UINT32 keyDistance)
{
    const size_t size = 0x2000;
    std::string body(size - sizeof(EFI_FIRMWARE_VOLUME_HEADER) - 0x10 - sizeof(EFI_FFS_FILE_HEADER), '\x55');
    const std::string key = weakTestKey();
    if (keyDistance != 0)
        body.replace(body.size() - keyDistance, key.size(), std::string(key.rbegin(), key.rend()));
    const UINT8 name = 0x32;
    return ffsVolume({ ffsFile(name, EFI_FV_FILETYPE_RAW, body) }, size);
}

static const UINT16 IMD_RECORD_MAJOR = 5;
static const UINT16 IMD_RECORD_MINOR = 9;
static const UINT16 IMD_RECORD_HOTFIX = 69;

// An $IMD record of the given name, version 5.9.69.0 and value, followed by its properties
std::string imdRecord(const std::string & name, const UINT16 value, const std::string & properties)
{
    std::string record(sizeof(IMD_RECORD), '\0');
    put(record, offsetof(IMD_RECORD, Type), 2, 1);
    put(record, offsetof(IMD_RECORD, Length), record.size() + properties.size(), 2);
    record.replace(offsetof(IMD_RECORD, Name), name.size(), name);
    const size_t version = offsetof(IMD_RECORD, Version);
    put(record, version, IMD_RECORD_MAJOR, 2);
    put(record, version + sizeof(UINT16), IMD_RECORD_MINOR, 2);
    put(record, version + 2 * sizeof(UINT16), IMD_RECORD_HOTFIX, 2);
    put(record, offsetof(IMD_RECORD, Value), value, 2);
    return record + properties;
}

std::string imdProperty(const std::string & key, const std::string & value)
{
    return std::string(1, (char)key.size()) + key + std::string(1, (char)value.size()) + value;
}

// An $IMD directory of the given records with its CRC-32, at the start of region 2 of the Intel image above
std::string imdImage(const std::vector<std::string> & records)
{
    std::string directory(sizeof(IMD_HEADER), '\0');
    put(directory, 0, IMD_SIGNATURE, 4);
    for (size_t i = 0; i < records.size(); i++)
        directory += records[i];
    put(directory, 4, directory.size(), 4);
    const Bytef* bytes = reinterpret_cast<const Bytef*>(directory.data());
    uLong crc = crc32(0, bytes, offsetof(IMD_HEADER, Crc32));
    crc = crc32(crc, bytes + sizeof(IMD_HEADER), (uInt)(directory.size() - sizeof(IMD_HEADER)));
    put(directory, offsetof(IMD_HEADER, Crc32), crc, 4);
    std::string image = intelImage(false);
    image.replace(0x1000, 0x1000, directory + std::string(0x1000 - directory.size(), '\xFF'));
    return image;
}
