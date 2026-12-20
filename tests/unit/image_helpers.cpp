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

#include <cstddef>
#include <cstdlib>
#include <set>
#include <string>
#include <vector>

#include "../../common/bytereader.h"
#include "../../common/crypto/sha2.h"
#include "../../common/ffsparser.h"
#include "../../common/formats/amd/amd_efs.h"
#include "../../common/formats/amd/amd_psp_directory.h"
#include "../../common/formats/amd/amd_psp_file.h"
#include "../../common/formats/intel/intel_boot_guard.h"
#include "../../common/formats/intel/intel_bpdt.h"
#include "../../common/formats/intel/intel_cse_extension.h"
#include "../../common/formats/intel/intel_fit.h"
#include "../../common/formats/intel/intel_flash_descriptor.h"
#include "../../common/formats/intel/intel_fpt.h"
#include "../../common/formats/intel/intel_ifwi.h"
#include "../../common/formats/intel/intel_imd.h"
#include "../../common/formats/intel/intel_me_code.h"
#include "../../common/formats/intel/intel_me_manifest.h"
#include "../../common/formats/uefi/uefi_acpi.h"
#include "../../common/formats/uefi/uefi_file.h"
#include "../../common/formats/uefi/uefi_pe.h"
#include "../../common/formats/uefi/uefi_pkcs7.h"
#include "../../common/formats/uefi/uefi_section.h"
#include "../../common/formats/uefi/uefi_vss.h"
#include "../../common/nvramparser.h"
#include "../../common/parserinvariants.h"
#include "../../common/resolver.h"
#include "../../common/third-party/brotli/include/brotli/encode.h"
#include "../../common/third-party/zlib/zlib.h"
#include "../../common/types.h"
#include "../../common/utility.h"
#include "unit_tests.h"

void put(std::string & bytes, const size_t offset, const UINT64 value, const size_t size)
{
    for (size_t i = 0; i < size; i++)
        bytes[offset + i] = (char)((value >> (8 * i)) & 0xFF);
}

UByteArray toBytes(const std::string & bytes)
{
    return UByteArray(bytes.data(), (int)bytes.size());
}

std::string ffsSection(const UINT8 type, const std::string & body)
{
    std::string section(4, '\0');
    put(section, 0, 4 + body.size(), 3);
    section[3] = (char)type;
    return section + body;
}

std::string ffsFileWithGuid(const std::string & guid, const UINT8 type, const std::string & body,
                            const UINT8 attributes)
{
    std::string header(24, '\0');
    header.replace(0, 16, guid.substr(0, 16));
    header[18] = (char)type;
    header[19] = (char)attributes;
    put(header, 20, 24 + body.size(), 3);
    UINT8 sum = 0;
    for (size_t i = 0; i < header.size(); i++)
        sum = (UINT8)(sum + (UINT8)header[i]);
    header[16] = (char)(0x100 - sum);
    header[17] = (char)0xAA;
    header[23] = (char)0xF8;
    return header + body;
}

std::string ffsFile(const UINT8 guidByte, const UINT8 type, const std::string & body, const UINT8 attributes)
{
    return ffsFileWithGuid(std::string(16, (char)guidByte), type, body, attributes);
}

std::string ffsVolume(const std::vector<std::string> & files, const size_t volumeSize)
{
    std::string body;
    for (size_t i = 0; i < files.size(); i++)
        body += files[i] + std::string((8 - files[i].size() % 8) % 8, '\xFF');
    const size_t size = volumeSize ? volumeSize : (0x48 + body.size() + 0x40 + 0xFF) & ~(size_t)0xFF;

    std::string header(0x48, '\0');
    const UINT8 ffs2Guid[16] = { 0x78, 0xE5, 0x8C, 0x8C, 0x3D, 0x8A, 0x1C, 0x4F,
                                 0x99, 0x35, 0x89, 0x61, 0x85, 0xC3, 0x2D, 0xD3 };
    for (size_t i = 0; i < 16; i++)
        header[0x10 + i] = (char)ffs2Guid[i];
    put(header, 0x20, size, 8);
    header.replace(0x28, 4, "_FVH");
    put(header, 0x2C, 0x0004FEFF, 4);
    put(header, 0x30, 0x48, 2);
    header[0x37] = 2;
    put(header, 0x38, 1, 4);
    put(header, 0x3C, size, 4);
    UINT16 sum = 0;
    for (size_t i = 0; i < header.size(); i += 2)
        sum = (UINT16)(sum + (UINT8)header[i] + ((UINT8)header[i + 1] << 8));
    put(header, 0x32, (UINT16)(0x10000 - sum), 2);
    return header + body + std::string(size - 0x48 - body.size(), '\xFF');
}

std::string volumeWithDataAt100h(const std::string & guid, const std::string & data)
{
    std::string volume = ffsVolume(std::vector<std::string>(), 0x2000);
    volume.replace(0x10, 16, guid);
    put(volume, 0x32, 0, 2);
    UINT16 sum = 0;
    for (size_t i = 0; i < 0x48; i += 2)
        sum = (UINT16)(sum + (UINT8)volume[i] + ((UINT8)volume[i + 1] << 8));
    put(volume, 0x32, (UINT16)(0x10000 - sum), 2);
    volume.replace(0x100, data.size(), data);
    return volume;
}

std::string nvramVolume(const std::string & store)
{
    return volumeWithDataAt100h(std::string(NVRAM_MAIN_STORE_VOLUME_GUID.constData(), 16), store);
}

void stateErasePolarity0(std::string & volume)
{
    put(volume, 0x2C, 0, 4);
    put(volume, 0x32, 0, 2);
    UINT16 sum = 0;
    for (size_t i = 0; i < 0x48; i += 2)
        sum = (UINT16)(sum + (UINT8)volume[i] + ((UINT8)volume[i + 1] << 8));
    put(volume, 0x32, (UINT16)(0x10000 - sum), 2);
}

std::string vss2Variable(const std::string & name, const std::string & data)
{
    std::string variable("\xAA\x55\x3F\0\7\0\0\0", 8);
    variable += std::string(28, '\0') + std::string(8, '\0') + std::string(16, '\x21');
    put(variable, 36, 2 * name.size() + 2, 4);
    put(variable, 40, data.size(), 4);
    for (size_t i = 0; i < name.size(); i++)
        variable += std::string(1, name[i]) + '\0';
    return variable + std::string(2, '\0') + data;
}

UINT32 topAddress(const size_t size, const size_t offset)
{
    return (UINT32)(0x100000000ULL - size + offset);
}

std::string fitTable(const std::vector<std::pair<UINT64, UINT8>> & entries, const UINT32 size)
{
    std::string fit(16 * (entries.size() + 1), '\0');
    fit.replace(0, 8, "_FIT_   ");
    put(fit, 8, entries.size() + 1, 3);
    put(fit, 12, 0x0100, 2);
    for (size_t i = 0; i < entries.size(); i++) {
        put(fit, 16 * (i + 1), entries[i].first, 8);
        put(fit, 16 * (i + 1) + 8, size, 3);
        put(fit, 16 * (i + 1) + 12, 0x0100, 2);
        fit[16 * (i + 1) + 14] = (char)entries[i].second;
    }
    return fit;
}

std::string topVolume(const std::vector<std::string> & files, const UINT32 fitAddress, const size_t size)
{
    std::string vtfBody(0xE8, '\0');
    put(vtfBody, vtfBody.size() - INTEL_FIT_POINTER_OFFSET, fitAddress, 4);
    const UINT8 vtfGuid[16] = { 0x2E, 0x06, 0xA0, 0x1B, 0x79, 0xC7, 0x82, 0x45,
                                0x85, 0x66, 0x33, 0x6A, 0xE8, 0xF7, 0x8F, 0x09 };
    const std::string vtf = ffsFileWithGuid(std::string(reinterpret_cast<const char*>(vtfGuid), 16),
                                            EFI_FV_FILETYPE_SECURITY_CORE, vtfBody);
    std::vector<std::string> all;
    size_t used = 0x48;
    for (size_t i = 0; i < files.size(); i++) {
        all.push_back(files[i]);
        used += (files[i].size() + 7) & ~(size_t)7;
    }
    all.push_back(ffsFile(0xFF, EFI_FV_FILETYPE_PAD, std::string(size - used - 0x18 - vtf.size(), '\xFF')));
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

std::string intelDescriptor(const std::vector<std::vector<UINT16>> & regions)
{
    std::string descriptor(0x1000, '\xFF');
    put(descriptor, 0x10, FLASH_DESCRIPTOR_SIGNATURE, 4);
    // The component section at 30h, the region section at 40h and the master section at 80h
    put(descriptor, 0x14, 0x00040003, 4);
    put(descriptor, 0x18, 0x80 >> 4, 4);
    put(descriptor, 0x1C, 0, 4);
    put(descriptor, 0x30, 0x00020000, 4);
    for (size_t k = 0; k < 16; k++) {
        put(descriptor, 0x40 + 4 * k, 0x7FFF, 2);
        put(descriptor, 0x42 + 4 * k, 0, 2);
    }
    for (size_t i = 0; i < regions.size(); i++) {
        put(descriptor, 0x40 + 4 * regions[i][0], regions[i][1], 2);
        put(descriptor, 0x42 + 4 * regions[i][0], regions[i][2], 2);
    }
    for (size_t k = 0; k < 4; k++)
        put(descriptor, 0x80 + 4 * k, 0xFFFF, 4);
    return descriptor;
}

std::string intelImage(const bool reserved)
{
    std::vector<std::vector<UINT16>> regions;
    regions.push_back(region(0, 0, 0));
    regions.push_back(region(2, 1, 1));
    regions.push_back(region(1, 2, 3));
    if (reserved)
        regions.push_back(region(13, 4, 4));
    std::string image = intelDescriptor(regions);
    image += std::string(0x1000, '\x5A');
    image += ffsVolume(std::vector<std::string>(), 0x2000);
    if (reserved)
        image += std::string(0x1000, '\x5A');
    return image;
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

std::string peWithSection()
{
    std::string pe = pe32Section(0, 0x0102, 0x10).substr(4);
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

std::string lzmaSection(const std::string & compressed)
{
    std::string header(20, '\0');
    header.replace(0, 16, std::string(EFI_GUIDED_SECTION_LZMA.constData(), 16));
    put(header, 16, 0x18, 2);
    put(header, 18, EFI_GUIDED_SECTION_PROCESSING_REQUIRED, 2);
    return ffsSection(EFI_SECTION_GUID_DEFINED, header + compressed);
}

std::string compressedSection(const UByteArray & stream, const UINT32 unpackedSize)
{
    std::string header(5, '\0');
    put(header, 0, unpackedSize, 4);
    put(header, 4, EFI_STANDARD_COMPRESSION, 1);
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

UINT32 fletcher32(const std::string & bytes)
{
    UINT32 c0 = 0xFFFF, c1 = 0xFFFF;
    const size_t words = bytes.size() / 2;
    for (size_t start = 0; start < words; start += 359) {
        for (size_t w = start; w < words && w < start + 359; w++) {
            c0 += (UINT8)bytes[2 * w] | ((UINT32)(UINT8)bytes[2 * w + 1] << 8);
            c1 += c0;
        }
        c0 = (c0 & 0xFFFF) + (c0 >> 16);
        c1 = (c1 & 0xFFFF) + (c1 >> 16);
    }
    c0 = (c0 & 0xFFFF) + (c0 >> 16);
    c1 = (c1 & 0xFFFF) + (c1 >> 16);
    return (c1 << 16) | c0;
}

std::string amdDirectory(const UINT32 cookie, const std::vector<std::string> & entries,
                         const UINT32 additionalInfo)
{
    std::string table(16, '\0');
    put(table, 0, cookie, 4);
    put(table, 8, entries.size(), 4);
    put(table, 12, additionalInfo, 4);
    for (size_t i = 0; i < entries.size(); i++)
        table += entries[i];
    put(table, 4, fletcher32(table.substr(8)), 4);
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

std::string hpBootBlock(const std::string & marker, const std::string & content, const size_t size)
{
    std::string block = marker;
    block.resize(0x10, '\x05');
    put(block, 0x0C, size, 4);
    block += std::string(0x100, '\x5A') + content;
    block.resize(size, '\xFF');
    return block;
}

std::string dellHashTable(const std::string & records)
{
    std::string table("ECCMBIST", 8);
    table += std::string(0x18, '\0');
    put(table, 0x08, 13, 4);
    put(table, 0x0C, 0x1000, 4);
    put(table, 0x10, 0x20, 4);
    put(table, 0x14, 0x5D0, 4);
    table += records;
    return std::string(0x40, '\xA5') + table + std::string(0x1000 - table.size(), '\0');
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
    std::string rom(0x400, '\x11');
    rom.replace(0, 3, "\x55\xAA\x02");
    put(rom, 0x18, 0x40, 2);
    rom.replace(0x40, 24, std::string("PCIR\x86\x80\x02\x01\0\0\x18\0\0\0\0\0\x02\0\0\0\0\x80\0\0", 24));
    rom[0x4F] = (char)baseClass;
    UINT8 sum = 0;
    for (size_t i = 0; i < rom.size(); i++)
        sum = (UINT8)(sum + (UINT8)rom[i]);
    rom[0x3FF] = (char)(rom[0x3FF] - sum);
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
    std::string data = std::string("BIOS_DATA_BLOCK \x8E\0\x16\0\0\0\xFE\x40\0", 25)
        + "1654Intel PCI Accelerated SVGA BIOS\r\nBuild Number: 1654 PC 14.34  06/12/2008\r\n";
    data.resize(0x100, '\0');
    put(data, 0x14, data.size(), 2);
    std::string table("$VBT CANTIGA        \x64\0\x30\0\0\0\0\0\x30\0\0\0", 32);
    table.resize(0x30, '\0');
    table += data;
    put(table, 0x18, table.size(), 2);
    putChecksum8(table, 0x1A);
    return table;
}

std::string jpegPicture()
{
    return std::string("\xFF\xD8\xFF\xE0\x00\x10JFIF\0\x01\x01\0\0\x01\0\x01\0\0", 20)
        + std::string("\xFF\xC0\x00\x0B\x08\x00\xC8\x01\x2C\x01\x01\x11\0", 13)
        + std::string("\xFF\xDA\x00\x08\x01\x01\0\0\x3F\0", 10)
        + std::string("code\xFF\0code\xFF\xD0"
                      "code\xFF\xD9",
                      18);
}

std::string nsdbRecord(const UINT64 skuId, const UINT16 defaultId, const std::string & data)
{
    std::string record(0x18, '\0');
    put(record, 0, record.size() + data.size(), 4);
    put(record, 4, 0x14, 1);
    put(record, 8, skuId, 8);
    put(record, 16, defaultId, 2);
    record += data;
    return record + std::string((8 - record.size() % 8) % 8, '\0');
}

std::string nsdbStore(const std::string & records)
{
    std::string header("NSDB" + std::string(12, '\0'));
    put(header, 4, header.size() + records.size(), 4);
    put(header, 8, header.size() + records.size(), 4);
    return header + records;
}

std::string nsdbSettings(const std::string & name)
{
    std::string wideName;
    for (size_t i = 0; i < name.size(); i++)
        wideName += std::string(1, name[i]) + std::string(1, '\0');
    wideName += std::string(2, '\0');
    std::string variable(0x20, '\0');
    put(variable, 0, NVRAM_VSS_VARIABLE_START_ID, 2);
    put(variable, 2, 0x3F, 1);
    put(variable, 4, 7, 4);
    put(variable, 8, wideName.size(), 4);
    put(variable, 12, 5, 4);
    variable.replace(16, 16, std::string(16, 'V'));
    variable += wideName + "12345";
    variable += std::string((4 - variable.size() % 4) % 4, '\0');
    std::string store(std::string(NVRAM_FDC_STORE_GUID.constData(), 16) + std::string(12, '\0') + variable);
    put(store, 16, store.size(), 4);
    store[20] = (char)NVRAM_VSS_VARIABLE_STORE_FORMATTED;
    store[21] = (char)NVRAM_VSS_VARIABLE_STORE_HEALTHY;
    return store;
}

UByteArray nsdbImage(const std::string & body)
{
    return toBytes(ffsVolume(std::vector<std::string>(1, ffsFile(0x51, EFI_FV_FILETYPE_RAW, body))));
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

void placeAmdDirectories(std::string & image, const std::vector<std::string> & biosEntries,
                         const UINT32 biosDirectoryInfo)
{
    const UINT32 imageAddress = 0xFFFC0000;
    const std::string pspDirectory = amdDirectory(AMD_PSP_DIRECTORY_HEADER_SIGNATURE, std::vector<std::string>());
    const std::string biosDirectory = amdDirectory(AMD_BIOS_HEADER_SIGNATURE, biosEntries, biosDirectoryInfo);
    image.replace(0x21000, pspDirectory.size(), pspDirectory);
    image.replace(0x22000, biosDirectory.size(), biosDirectory);
    const UINT32 efs = AMD_EMBEDDED_FIRMWARE_OFFSET;
    put(image, efs, AMD_EMBEDDED_FIRMWARE_SIGNATURE, 4);
    put(image, efs + offsetof(AMD_EMBEDDED_FIRMWARE, PSP_Directory), imageAddress + 0x21000, 4);
    put(image, efs + offsetof(AMD_EMBEDDED_FIRMWARE, BIOS1_Entry), imageAddress + 0x22000, 4);
}

std::string bootPartition(const std::vector<std::string> & names)
{
    std::string file(0x1000, '\xFF');
    file.replace(0, 0x14 + 24 * names.size(), std::string(0x14 + 24 * names.size(), '\0'));
    file.replace(0x00, 4, "$CPD");
    put(file, 0x04, names.size(), 4);
    put(file, 0x08, 2, 1);
    put(file, 0x09, 1, 1);
    put(file, 0x0A, 0x14, 1);
    file.replace(0x0C, 4, "IBBP");
    for (size_t i = 0; i < names.size(); i++) {
        const size_t entry = 0x14 + 24 * i;
        file.replace(entry, names[i].size(), names[i]);
        put(file, entry + 12, 0x1000 + 0x4000 * i, 4);
        put(file, entry + 16, 0x4000, 4);
        file += topVolume(std::vector<std::string>(), 0, 0x4000);
    }
    return file;
}

std::string splitBootPartition(const std::string & data, const UINT32 flags)
{
    std::string partition(0x1000, '\xFF');
    partition.replace(0, 0x24, std::string(0x24, '\0'));
    put(partition, 0x00, BPDT_GREEN_SIGNATURE, 4);
    put(partition, 0x04, 1, 2);
    put(partition, 0x06, BPDT_HEADER_VERSION_1, 1);
    put(partition, 0x18, BPDT_ENTRY_TYPE_OBBP | flags << 16, 4);
    put(partition, 0x1C, 0x1000, 4);
    put(partition, 0x20, data.size(), 4);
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

std::string amdImageWithHpCopy(const UINT32 copySize)
{
    std::string bytes(0x40000, '\xFF');
    placeAmdDirectories(bytes, std::vector<std::string>());
    bytes.replace(0x24000, 0x1000, bytes.substr(0x21000, 0x1000));
    bytes.replace(0x25000, 0x1000, bytes.substr(0x22000, 0x1000));
    const std::string entries = hpLayoutEntry(0x05, 0xFFFE1000, 0x2000)
        + hpLayoutEntry(0x12, 0xFFFE4000, copySize)
        + std::string(16, '\0');
    const std::string volume = ffsVolume(std::vector<std::string>(1, hpLayoutFile(entries)));
    bytes.replace(0x30000, volume.size(), volume);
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

std::string hpControllerFirmware()
{
    const std::string modulus = bytesOfHex(manifestKeyModulus);
    const std::string signature = bytesOfHex(hpControllerSignature);
    std::string header(0x330, '\0');
    put(header, 0, 0x16788761, 4);
    put(header, 4, 0x01F14444, 4);
    header.replace(0x8, modulus.size(), std::string(modulus.rbegin(), modulus.rend()));
    header.replace(0x208, signature.size(), std::string(signature.rbegin(), signature.rend()));
    put(header, 0x308, 0x00041329, 4);
    put(header, 0x30C, 0x10040000, 4);
    put(header, 0x310, 0x10040010, 4);
    put(header, 0x314, 0x100, 4);
    put(header, 0x318, 0x1C, 4);
    put(header, 0x31C, 0x20, 4);
    return header + std::string(0x100, '\x3C') + std::string(0x1C, '\x5A') + std::string(0x20, '\xC3');
}

const char smscControllerSignature[] =
    "063BADCDDC157EEE47146AF04B624BA0C6FC802B36E9E0E204ECA055E0B154A506F7DAD61FC5AEA03FFBFF1D573269DD"
    "8AD5704618BFA4145F1963E5BD298CC76883542A8BA18F252FCA3B14EF7632D619589877B40798AB3583D54EF06D5F01"
    "8D2F2188DE08EB4081A7FBFB2A2D8F20A856A7E0E54AF0E9F8208D92ABE4768F327E7F1C9540265DBADBBEC26649504D"
    "BE45109B973AFC3EA8180E047C6CF4E8D1F95AFC1F75BD128D7D99C9499D637269AC2E2321A3CEDBA1C96DBBBA242E8A"
    "D710DE50AD0FFD49DDDE91908602056638886A867A7343D8E89A446A8AC6937DEDFC9D684F1A22C7CC0CFB032E89803C"
    "A24196245998D2C67CD8A3A8A59884CF";

std::string smscControllerFirmware()
{
    const std::string modulus = bytesOfHex(manifestKeyModulus);
    const std::string signature = bytesOfHex(smscControllerSignature);
    std::string header(0x240, '\0');
    put(header, 0, 0x534D5343, 4);
    put(header, 5, 0x020300, 3);
    put(header, 0x8, 0x00100000, 4);
    put(header, 0xC, 0x00100164, 4);
    put(header, 0x10, 2, 2);
    put(header, 0x14, 0x240, 4);
    put(header, 0x20, 0x10001, 4);
    header.replace(0x30, modulus.size(), std::string(modulus.rbegin(), modulus.rend()));
    return header + std::string(0x80, '\x3C') + std::string(signature.rbegin(), signature.rend());
}

std::string zlibSection(const std::string & payload)
{
    uLongf streamSize = compressBound((uLong)payload.size());
    std::string stream(streamSize, '\0');
    if (compress2(reinterpret_cast<Bytef*>(&stream[0]), &streamSize,
                  reinterpret_cast<const Bytef*>(payload.data()), (uLong)payload.size(), 9)
        != Z_OK)
        return std::string();
    stream.resize(streamSize);
    std::string header(20, '\0');
    header.replace(0, 16, std::string(EFI_GUIDED_SECTION_ZLIB_AMD.constData(), 16));
    put(header, 16, 0x18, 2);
    put(header, 18, EFI_GUIDED_SECTION_PROCESSING_REQUIRED, 2);
    std::string amdHeader(0x100, '\0');
    put(amdHeader, 0x14, stream.size(), 4);
    return ffsSection(EFI_SECTION_GUID_DEFINED, header + amdHeader + stream);
}

std::string brotliSection(const std::string & stream, const size_t unpackedSize, const UINT64 memory)
{
    std::string header(20 + sizeof(EFI_BROTLI_SECTION_HEADER), '\0');
    header.replace(0, 16, std::string(EFI_GUIDED_SECTION_BROTLI.constData(), 16));
    put(header, 16, 0x18, 2);
    put(header, 18, EFI_GUIDED_SECTION_PROCESSING_REQUIRED, 2);
    put(header, 20, unpackedSize, 8);
    put(header, 28, memory, 8);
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

std::string tiConfiguration(const UINT16 vendorId, const UINT16 productId)
{
    std::string data(0x7DC, '\0');
    put(data, 0, 0xACEA0003, 4);
    put(data, 6, vendorId, 2);
    put(data, 8, productId, 2);
    put(data, 0x100, 0x12345678, 4);
    std::string hash(SHA256_HASH_SIZE, '\0');
    sha256(data.data(), (unsigned long)data.size(), &hash[0]);
    return std::string(4, '\0') + hash + data;
}

std::string tiBlockHeader(const UINT16 number, const UINT16 size)
{
    std::string header(8, '\0');
    put(header, 0, number, 2);
    put(header, 2, size, 2);
    put(header, 4, 100, 2);
    put(header, 6, 0x77, 2);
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

std::string microcodeUpdate(const UINT32 dataSize, const UINT32 totalSize)
{
    std::string update(totalSize, '\0');
    put(update, 0, 1, 4);
    put(update, 8, 0x2020, 2);
    update[10] = 0x15;
    update[11] = 0x06;
    put(update, 12, 0x000906A3, 4);
    put(update, 20, 1, 4);
    put(update, 28, dataSize, 4);
    put(update, 32, totalSize, 4);
    for (size_t i = 48; i < 48 + dataSize; i++)
        update[i] = (char)(i * 7);
    UINT32 sum = 0;
    for (size_t i = 0; i < update.size(); i += 4)
        sum += (UINT32)((UINT8)update[i]
                        | ((UINT8)update[i + 1] << 8)
                        | ((UINT8)update[i + 2] << 16)
                        | ((UINT32)(UINT8)update[i + 3] << 24));
    put(update, 16, (UINT32)(0 - sum), 4);
    return update;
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
            && (!index.isValid() || messages[i].index == index))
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

static const char* hashAlgorithmName(const UINT16 algorithm)
{
    switch (algorithm) {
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

// A Boot Guard v2 key signature: a 2048-bit RSA key of modulus bytes C3h and exponent 10001h, and a signature
// that doesn't verify
std::string keySignatureV2()
{
    std::string signature = std::string(1 + 2 + 1 + 2 + 4, '\0')
        + std::string(256, '\xC3')
        + std::string(2, '\0')
        + std::string(1 + 2 + 2, '\0')
        + std::string(256, '\x3C');
    signature[0] = 0x10;
    put(signature, 1, 1, 2);
    signature[3] = 0x10;
    put(signature, 4, 2048, 2);
    put(signature, 6, 0x10001, 4);
    put(signature, 10 + 256, TCG_SIGNATURE_SCHEME_ID_RSASSA, 2);
    signature[12 + 256] = 0x10;
    put(signature, 13 + 256, 2048, 2);
    put(signature, 15 + 256, TCG_HASH_ALGORITHM_ID_SHA256, 2);
    return signature;
}

// A Boot Guard v2 Key Manifest with one hash and a 2048-bit key signature that doesn't verify
std::string keyManifestV2()
{
    std::string manifest =
        std::string("__KEYM__") + std::string(16 + 12, '\0') + std::string(SHA256_HASH_SIZE, '\x5A');
    manifest[8] = 0x21;
    put(manifest, 12, manifest.size(), 2);
    manifest[17] = 1;
    manifest[18] = 3;
    manifest[19] = 1;
    put(manifest, 20, TCG_HASH_ALGORITHM_ID_SHA256, 2);
    put(manifest, 22, 1, 2);
    put(manifest, 24, 1, 8);
    put(manifest, 32, TCG_HASH_ALGORITHM_ID_SHA256, 2);
    put(manifest, 34, SHA256_HASH_SIZE, 2);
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

std::string acmV3(const UINT32 moduleDwords, const size_t length)
{
    std::string acm(length, '\0');
    put(acm, 0, 2, 2);
    put(acm, 2, 1, 2);
    put(acm, 4, ACM_V3_HEADER_DWORDS, 4);
    put(acm, 8, 0x30000, 4);
    put(acm, 0x10, 0x8086, 4);
    put(acm, 0x18, moduleDwords, 4);
    put(acm, 0x78, 0x60, 4);
    return acm;
}

UByteArray componentImage(const std::string & component)
{
    const std::string data(8, '\x3C');
    return toBytes(
        topVolume(std::vector<std::string>(1, ffsFile(0x47, EFI_FV_FILETYPE_RAW, data + component + data))));
}

UByteArray manifestImage(const std::vector<std::string> & manifests, const std::vector<size_t> & listed,
                         const UINT8 type, const UINT32 entrySize)
{
    std::vector<std::string> files;
    files.push_back(ffsFile(0x41, EFI_FV_FILETYPE_RAW, std::string(16, 'x')));
    std::vector<size_t> bodies;
    size_t offset = 0x70;
    for (size_t i = 0; i < manifests.size(); i++) {
        files.push_back(ffsFile((UINT8)(0x42 + i), EFI_FV_FILETYPE_RAW, manifests[i]));
        bodies.push_back(offset + 0x18);
        offset += (0x18 + manifests[i].size() + 7) & ~(size_t)7;
    }
    std::vector<std::pair<UINT64, UINT8>> entries;
    for (size_t i = 0; i < listed.size(); i++)
        entries.push_back(std::make_pair((UINT64)topAddress(0x10000, bodies[listed[i]]), type));
    const UINT32 size = entrySize ? entrySize : (UINT32)manifests[0].size();
    files.push_back(ffsFile(0x46, EFI_FV_FILETYPE_RAW, fitTable(entries, size)));
    return toBytes(topVolume(files, topAddress(0x10000, offset + 0x18)));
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
    manifest[8] = 0x10;
    manifest[9] = 1;
    manifest[11] = 1;
    put(manifest, 12, TCG_HASH_ALGORITHM_ID_SHA256, 2);
    put(manifest, 14, SHA256_HASH_SIZE, 2);
    std::string key(10, '\0');
    key[0] = 0x10;
    put(key, 1, INTEL_BOOT_GUARD_KEY_ALGORITHM_RSA, 2);
    key[3] = 0x10;
    put(key, 4, modulus.size() * 8, 2);
    put(key, 6, 0x10001, 4);
    std::string signature(7, '\0');
    put(signature, 0, TCG_SIGNATURE_SCHEME_ID_RSASSA, 2);
    signature[2] = 0x10;
    put(signature, 3, modulus.size() * 8, 2);
    put(signature, 5, TCG_HASH_ALGORITHM_ID_SHA256, 2);
    return manifest + key + std::string(modulus.rbegin(), modulus.rend()) + signature + bytesOfHex(signatureHex);
}

std::string bootPolicyV1(const std::string & ibbHash, const SegmentList & segments)
{
    std::string policy = std::string("__ACBP__") + std::string(8, '\0');
    policy[8] = 0x10;
    put(policy, 14, 0x10, 2);
    std::string ibbs = std::string("__IBBS__") + std::string(125 + 12 * segments.size(), '\0');
    ibbs[8] = 1;
    put(ibbs, 56, TCG_HASH_ALGORITHM_ID_SHA256, 2);
    put(ibbs, 96, TCG_HASH_ALGORITHM_ID_SHA256, 2);
    put(ibbs, 98, SHA256_HASH_SIZE, 2);
    ibbs.replace(100, SHA256_HASH_SIZE, ibbHash);
    ibbs[132] = (char)segments.size();
    for (size_t i = 0; i < segments.size(); i++) {
        put(ibbs, 133 + 12 * i + 4, segments[i].first, 4);
        put(ibbs, 133 + 12 * i + 8, segments[i].second, 4);
    }
    return policy + ibbs + std::string("__PMSG__\x10") + keySignatureV2();
}

std::string bootPolicyV2(const UINT16 postIbbAlgorithm, const std::string & postIbbHash,
                         const HashList & ibbHashes, const SegmentList & segments, const std::string & elements)
{
    std::string ibbs = std::string("__IBBS__") + std::string(4 + 48, '\0');
    ibbs[8] = 0x20;
    ibbs += std::string(4, '\0') + postIbbHash + std::string(4 + 2 + 2, '\0');
    put(ibbs, 12 + 48, postIbbAlgorithm, 2);
    put(ibbs, 12 + 48 + 2, postIbbHash.size(), 2);
    std::string hashes;
    for (size_t i = 0; i < ibbHashes.size(); i++) {
        std::string hash(4, '\0');
        put(hash, 0, ibbHashes[i].first, 2);
        put(hash, 2, ibbHashes[i].second.size(), 2);
        hashes += hash + ibbHashes[i].second;
    }
    put(ibbs, ibbs.size() - 4, hashes.size(), 2);
    put(ibbs, ibbs.size() - 2, ibbHashes.size(), 2);
    ibbs += hashes + std::string(4 + 3 + 1, '\0');
    ibbs[ibbs.size() - 1] = (char)segments.size();
    for (size_t i = 0; i < segments.size(); i++) {
        std::string segment(12, '\0');
        put(segment, 4, segments[i].first, 4);
        put(segment, 8, segments[i].second, 4);
        ibbs += segment;
    }
    put(ibbs, 10, ibbs.size(), 2);
    std::string pmsg = std::string("__PMSG__") + std::string(4, '\0');
    pmsg[8] = 0x20;
    put(pmsg, 10, pmsg.size(), 2);
    const std::string signature = keySignatureV2();
    std::string header = std::string("__ACBP__") + std::string(12, '\0');
    header[8] = 0x23;
    put(header, 10, 0x14, 2);
    put(header, 12, header.size() + ibbs.size() + elements.size() + pmsg.size(), 2);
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
    return bootPolicyV1(hash, SegmentList(listed, std::make_pair(topAddress(0x10000, 0x60), (UINT32)0x10)));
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
    std::string entry(16 + 4, '\0');
    entry.replace(0, 4, tag);
    put(entry, 4, address, 4);
    put(entry, 8, size, 4);
    put(entry, 12, entry.size() + SHA256_HASH_SIZE, 2);
    put(entry, 14, 1, 2);
    put(entry, 16, TCG_HASH_ALGORITHM_ID_SHA256, 2);
    put(entry, 18, SHA256_HASH_SIZE, 2);
    std::string body = std::string(12, '\0') + entry + std::string(SHA256_HASH_SIZE, '\x5A');
    put(body, 2, body.size() - 4, 2);
    put(body, 4, 3, 4);
    put(body, 8, 1, 4);
    std::string element = std::string("__PMDA__") + std::string(4, '\0');
    element[8] = 0x20;
    put(element, 10, element.size() + body.size(), 2);
    return element + body;
}

// Made with openssl cms -sign -binary: the first with -md sha256 -nosmimecap, the second with -noattr -md sha384
// and cut out of its ContentInfo
static const char* const SIGNATURE_WITH_ATTRIBUTES =
    "3082067706092A864886F70D010702A082066830820664020101310D300B0609608648016503040201300B06092A864886F70D0107"
    "01A082042F3082042B30820313A00302010202021003300D06092A864886F70D01010B05003074310B300906035504061302434E31"
    "0B300906035504080C02534831123010060355040A0C095469616E6F436F7265310E300C060355040B0C0545444B49493110300E06"
    "035504030C07546573745375623122302006092A864886F70D010901161365646B6969407469616E6F636F72652E6F7267301E170D"
    "3137303431303038333830345A170D3138303431303038333830345A3075310B300906035504061302434E310B300906035504080C"
    "02534831123010060355040A0C095469616E6F436F7265310E300C060355040B0C0545444B49493111300F06035504030C08546573"
    "74436572743122302006092A864886F70D010901161365646B6969407469616E6F636F72652E6F726730820122300D06092A864886"
    "F70D01010105000382010F003082010A0282010100F7BED8D5FF4DFD2258C26060C5CCA163A2BDE5FD146C7D61CC07F812A7F593D9"
    "1E283A0AC67A075EDFC0159E93CAC83803915BC14BF94C9186C9CA17FA0A8CC37B6B088B8DA7248EAF26D1B3C51D5978749A28BA51"
    "E648F0AC44C786FE95ACE0354F5A2228175BAF5CDE8C677CEDD21A1F82A3E71A32501741CB102ACFAB206FEEC8ADF5F21A359FDC96"
    "A711DD9A9D5D04547C493B744F2983E66334D6BFE564C6C12041EC87A4BB88C66CAC9BBE98FA16D10FFFC6320090B77CE0FE6383C8"
    "4029C5C7359C84E1AB15CA1EAA07FF84B873A2246F6A5827BE37336E8DD6E2C805C050FF5B1A03A9BD65D66A07C8EB9BC39A1309D0"
    "FE27E430745975902906F8AF0203010001A381C53081C230090603551D1304023000301106096086480186F84201010404030205A0"
    "303306096086480186F842010D042616244F70656E53534C2047656E65726174656420436C69656E74204365727469666963617465"
    "301D0603551D0E04160414C0084B828E22FF705ACFFA5F2110259CB6AF90F9301F0603551D23041830168014D69D66D6497CFA208D"
    "5D75692A410A7A035AA5EB300E0603551D0F0101FF0404030205E0301D0603551D250416301406082B0601050507030206082B0601"
    "0505070304300D06092A864886F70D01010B050003820101003BBD81DDA64F6EEB776930A02DE4CACA53D771567FF0BAA35A61032E"
    "72F40BA5C135D9F816321576C0E1E59A4DDF271ABB0A70FC4156916CBDCE41859040303EB0635227DAFBD56145113FBEF78467CBA0"
    "734F3F9D92BBC84B859A2FFBCB675EDCFE03AC302654961A1DC437124A469C85A6F7784FD54C4CCE3149B8D5861E5BB5122283524A"
    "09164A7C1941581C220F7717D5FA948AF4224EABC4732AD8C6A78AE4A1E9C32324C19819FDBFE7C4F248879FAD74DED80DD3290476"
    "ECE6237D724E97F1FBBBEE074BD015080EDBF4D8A1479892868E47AD6A8D0B8326BB3F03F2214E2369D671E93CE92B43B30B68A83B"
    "6EC9E9176E5CC5E65418D20A2A0E292C3182020E3082020A020101307A3074310B300906035504061302434E310B30090603550408"
    "0C02534831123010060355040A0C095469616E6F436F7265310E300C060355040B0C0545444B49493110300E06035504030C075465"
    "73745375623122302006092A864886F70D010901161365646B6969407469616E6F636F72652E6F726702021003300B060960864801"
    "6503040201A069301806092A864886F70D010903310B06092A864886F70D010701301C06092A864886F70D010905310F170D323631"
    "3231353135313734375A302F06092A864886F70D01090431220420BA709D671CC11DB6BE6FC0F7D2862219FAA4843B8764B8F02EB1"
    "DDC56AE70429300D06092A864886F70D010101050004820100DE9DFBA985FEB06198A205237050A1FDDB446057D326763627B9A000"
    "AE62E3FCB772789BD03E106FFE82767F17E8AC473793564B3581F5834169A03721FC8EEE64E358C498A4D4617978CA145830B2650B"
    "9D9A22AD242748B4E99F97CC48ABF33DF0EF087FAF051FBF7ACCB1A9BEB8A7703FB02048EAE1DE31790F30C6875E7CE36422FED35A"
    "F173389B9A4EF0ACD7C4FD22B28EEC7371732267F81775BFB8EC8E50F2B1817EF4E161C2AF2256CD7EAD2DE8A82463A6524A06BACA"
    "BD7DE36D0BBE28D0F15AAC0D7A1F1E296204C963E2DC4997076222E9E2E8677806A4EE7EE6E176030A6CDAEB17B4F3B07C6A85931C"
    "DF59EF9D51CB29BF8710498359364489";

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
static std::string derElement(const UINT8 tag, const std::string & value)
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

std::string pkcs7SignatureHolding(const std::string & data)
{
    const std::vector<std::string> info = derChildren(pkcs7TestSignature(true));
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
    std::string table = signature + std::string(6, '\0') + oemIds + oemRevision + creatorId + creatorRevision;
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
                  reinterpret_cast<const Bytef*>(payload.data()), (uLong)payload.size(), 9)
        != Z_OK)
        return std::string();
    stream.resize(streamSize);
    std::string bios(0x100, '\0');
    put(bios, 0x14, stream.size(), 4);
    bios += stream;

    std::string image(0x40000, '\xFF');
    UINT32 biosOffset = 0x23000;
    if (inVolume) {
        std::string guided(20, '\0');
        guided.replace(0, 16, std::string(EFI_GUIDED_SECTION_ZLIB_AMD.constData(), 16));
        put(guided, 16, 0x18, 2);
        put(guided, 18, EFI_GUIDED_SECTION_PROCESSING_REQUIRED, 2);
        const std::string section = ffsSection(EFI_SECTION_GUID_DEFINED, guided + bios);
        const std::string volume =
            ffsVolume(std::vector<std::string>(1, ffsFile(0x52, EFI_FV_FILETYPE_FREEFORM, section)));
        image.replace(volumeOffset, volume.size(), volume);
        // The PSP reads the data from the header on: past the volume, file and section headers
        biosOffset = volumeOffset + 0x48 + 0x18 + 0x18;
    }
    else {
        image.replace(biosOffset, bios.size(), bios);
    }

    std::string entry(24, '\0');
    entry[0] = (char)AMD_BIOS_BIN;
    put(entry, 2, 0x000B, 2); // reset image, copy image, compressed
    put(entry, 4, bios.size(), 4);
    put(entry, 8, imageAddress + biosOffset, 8);
    put(entry, 16, destination, 8);
    placeAmdDirectories(image, std::vector<std::string>(1, entry), biosDirectoryInfo);
    return image;
}

// The header of a PSP file and its signed data, with a signature of 100h bytes. The size can be left out of the
// header, as some files do
std::string pspFileWithHeader(const std::string & signedData, const bool withMark, const bool withSize)
{
    std::string file(0x100, '\0');
    if (withMark)
        put(file, 0x10, AMD_PSP_FILE_HEADER_SIGNATURE, 4);
    put(file, 0x14, signedData.size(), 4);
    put(file, 0x30, 1, 4);
    if (withSize)
        put(file, 0x6C, 0x200 + signedData.size(), 4);
    return file + signedData + std::string(0x100, '\x5A');
}

// A 256 KB AMD image whose PSP directory names the file at 24000h as the first stage of AMD's boot loader
std::string amdImageWithPspFile(const std::string & file, const UINT32 entrySize)
{
    const UINT32 imageAddress = 0xFFFC0000;
    std::string bytes(0x40000, '\xFF');
    const std::string directory =
        amdDirectory(AMD_PSP_DIRECTORY_HEADER_SIGNATURE,
                     std::vector<std::string>(1, pspEntry(AMD_ABL0, entrySize, imageAddress + 0x24000)));
    bytes.replace(0x21000, directory.size(), directory);
    bytes.replace(0x24000, file.size(), file);
    put(bytes, AMD_EMBEDDED_FIRMWARE_OFFSET, AMD_EMBEDDED_FIRMWARE_SIGNATURE, 4);
    put(bytes, AMD_EMBEDDED_FIRMWARE_OFFSET + offsetof(AMD_EMBEDDED_FIRMWARE, PSP_Directory),
        imageAddress + 0x21000, 4);
    return bytes;
}

// A 40 MB AMD image with its structure at 20000h, its PSP directory at 21000h and a BIOS directory at 22000h
// whose entries are flash offsets, with an APCB of 1000h bytes at the offset given
std::string amdImageWithApcbAt(const UINT32 apcbOffset)
{
    std::string bytes(0x2800000, '\xFF');
    bytes.replace(apcbOffset, 0x1000, std::string(0x1000, 'a'));
    std::string entry(24, '\0');
    entry[0] = (char)AMD_BIOS_APCB;
    put(entry, 4, 0x1000, 4);
    put(entry, 8, apcbOffset, 8);
    put(entry, 16, 0xFFFFFFFFFFFFFFFFULL, 8);
    const std::string pspDirectory = amdDirectory(AMD_PSP_DIRECTORY_HEADER_SIGNATURE, std::vector<std::string>());
    const std::string biosDirectory =
        amdDirectory(AMD_BIOS_HEADER_SIGNATURE, std::vector<std::string>(1, entry), 1u << 29);
    bytes.replace(0x21000, pspDirectory.size(), pspDirectory);
    bytes.replace(0x22000, biosDirectory.size(), biosDirectory);
    const UINT32 efs = 0x20000;
    put(bytes, efs, AMD_EMBEDDED_FIRMWARE_SIGNATURE, 4);
    put(bytes, efs + offsetof(AMD_EMBEDDED_FIRMWARE, PSP_Directory), 0xFF021000, 4);
    put(bytes, efs + offsetof(AMD_EMBEDDED_FIRMWARE, BIOS1_Entry), 0xFF022000, 4);
    return bytes;
}

// Intel ME regions and CSE partitions

// An ME region file of 2000h bytes: the ROM bypass vector given, then a partition table of one code partition,
// FTPR at 1000h and 1000h long, with a header of the length given and a checksum making its bytes add up to 0
std::string meRegionFile(const std::string & vector, const UINT8 headerLength)
{
    std::string file(0x2000, '\xFF');
    file.replace(0, 0x10, vector);
    file.replace(0x10, 0x20, std::string(0x20, '\0'));
    put(file, 0x10, FPT_HEADER_SIGNATURE, 4);
    put(file, 0x14, 1, 4);
    file[0x18] = 0x20;
    file[0x19] = 0x10;
    file[0x1A] = (char)headerLength;
    file.replace(0x30, 0x20, std::string(0x20, '\0'));
    file.replace(0x30, 4, "FTPR");
    put(file, 0x38, 0x1000, 4);
    put(file, 0x3C, 0x1000, 4);
    const size_t start = 0x30 - headerLength;
    file[0x1B] = (char)calculateChecksum8(reinterpret_cast<const UINT8*>(file.data() + start), headerLength);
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

// The manifest an ME 6 or 7 code partition starts with: the header, version 6.2.50.1062, the partition name and
// 8 bytes, no module entries, then the extensions given, with the manifest's size covering them
std::string meManifest(const std::string & name, const std::string & extensions)
{
    std::string manifest(0x290, '\0');
    put(manifest, 0x00, 4, 4);
    put(manifest, 0x04, 0x284 / 4, 4);
    put(manifest, 0x08, 0x10000, 4);
    put(manifest, 0x10, 0x8086, 4);
    manifest.replace(0x1C, 4, "$MN2");
    put(manifest, 0x24, 6, 2);
    put(manifest, 0x26, 2, 2);
    put(manifest, 0x28, 50, 2);
    put(manifest, 0x2A, 1062, 2);
    manifest.replace(0x284, 4, name);
    manifest += extensions;
    put(manifest, 0x18, manifest.size() / 4, 4);
    return manifest;
}

// An update partition's entry naming a code partition at the offset given from the entry, with the partition's
// SHA-256 stored byte-reversed
std::string udcEntry(const std::string & name, const UINT32 offset, const std::string & partition)
{
    std::string entry(0x44, '\0');
    entry.replace(0, 4, "$UDC");
    put(entry, 0x04, 0x44 / 4, 4);
    entry.replace(0x08, 4, name);
    UINT8 hash[32];
    sha256(partition.data(), (unsigned long)partition.size(), hash);
    for (size_t i = 0; i < 32; i++)
        entry[0x0C + i] = (char)hash[31 - i];
    entry.replace(0x2C, 4, name);
    put(entry, 0x3C, offset, 4);
    put(entry, 0x40, partition.size(), 4);
    return entry;
}

// An update partition's entry giving the glue partition's place from the entry, or offset and size 0 for none
std::string gltExtension(const UINT32 offset, const UINT32 size)
{
    std::string extension(0x10, '\0');
    extension.replace(0, 4, "$GLT");
    put(extension, 0x04, 0x10 / 4, 4);
    put(extension, 0x08, offset, 4);
    put(extension, 0x0C, size, 4);
    return extension;
}

std::string mcpExtension(const UINT32 codeSize, const UINT32 manifestSize)
{
    std::string extension(0x38, '\0');
    extension.replace(0, 4, "$MCP");
    put(extension, 0x04, 0x38 / 4, 4);
    put(extension, 0x08, codeSize, 4);
    put(extension, 0x0C, manifestSize, 4);
    return extension;
}

// An ME 6 update image: the update partition at 0, whose entries name FTPR at 1000h and NFTP at 2000h, and
// with glue, an 800h-byte GLUT partition at 3000h
std::string me6UpdateImage(const bool glue)
{
    const std::string ftpr = padTo(meManifest("FTPR", std::string()), 0x1000, 'f');
    const std::string nftp = padTo(meManifest("NFTP", std::string()), 0x1000, 'n');
    std::string glt = gltExtension(0, 0);
    std::string glut;
    if (glue) {
        glt = gltExtension(0x3000 - 0x318, 0x800);
        glut = padTo("GLUT", 0x800, 'g');
    }
    const std::string updp =
        meManifest("UPDP", udcEntry("FTPR", 0x1000 - 0x290, ftpr) + udcEntry("NFTP", 0x2000 - 0x2D4, nftp) + glt);
    return padTo(updp, 0x1000, '\0') + ftpr + nftp + glut;
}

// A file holding one CSE partition: a version 2 CPD named TEST with one entry of 100h bytes at 40h, then FFh
std::string cpdFile(const UINT8 headerVersion, const UINT32 entries)
{
    std::string file(0x1000, '\xFF');
    file.replace(0, 0x40, std::string(0x40, '\0'));
    file.replace(0x00, 4, "$CPD");
    put(file, 0x04, entries, 4);
    put(file, 0x08, headerVersion, 1);
    put(file, 0x09, 1, 1);
    put(file, 0x0A, 0x14, 1);
    file.replace(0x0C, 4, "TEST");
    file.replace(0x14, 4, "data");
    put(file, 0x14 + 12, 0x40, 4);
    put(file, 0x14 + 16, 0x100, 4);
    file.replace(0x40, 0x100, std::string(0x100, 'd'));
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
    put(partition, 0x04, 1, 4);
    put(partition, 0x08, headerVersion, 1);
    put(partition, 0x09, 1, 1);
    put(partition, 0x0A, tableHeader, 1);
    partition.replace(0x0C, 4, name);
    partition.replace(tableHeader, 8, std::string(name) + ".man");
    put(partition, tableHeader + 12, manifest, 4);
    put(partition, tableHeader + 16, manifestSize, 4);
    put(partition, manifest + offsetof(CPD_MANIFEST_HEADER, HeaderType), ME_MANIFEST_HEADER_TYPE, 4);
    put(partition, manifest + offsetof(CPD_MANIFEST_HEADER, HeaderLength), sizeof(CPD_MANIFEST_HEADER) / 4, 4);
    put(partition, manifest + offsetof(CPD_MANIFEST_HEADER, Vendor), ME_MANIFEST_VENDOR_INTEL, 4);
    put(partition, manifest + offsetof(CPD_MANIFEST_HEADER, Size), manifestSize / 4, 4);
    put(partition, manifest + offsetof(CPD_MANIFEST_HEADER, HeaderId), ME_MANIFEST_HEADER_ID, 4);
    put(partition, extensions, CPD_EXT_TYPE_FEATURE_PERMISSIONS, 4);
    put(partition, extensions + 4, 0x10, 4);
    put(partition, extensions + 8, 1, 4);
    put(partition, extensions + 0x10, extensionType, 4);
    put(partition, extensions + 0x14, sizeof(CPD_EXT_PARTITION_INFO), 4);
    partition.replace(extensions + 0x18, 4, name);
    put(partition, extensions + 0x1C, partitionLength, 4);
    return partition;
}

// An ME update file whose only listed partition ends at 1F40h, with the bytes given behind it
std::string meUpdateFileWith(const std::string & unlisted)
{
    std::string file = meRegionFile(std::string(0x10, '\xFF'), 0x20);
    put(file, 0x3C, 0xF40, 4);
    return file.substr(0, 0x1F40) + unlisted;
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

// A BPDT with one entry, for a code partition of the size given at 1000h
std::string bpdtPartition(const std::string & partition)
{
    std::string data(0x1000, '\xFF');
    data.replace(0, sizeof(BPDT_HEADER) + sizeof(BPDT_ENTRY),
                 std::string(sizeof(BPDT_HEADER) + sizeof(BPDT_ENTRY), '\0'));
    put(data, 0x00, BPDT_GREEN_SIGNATURE, 4);
    put(data, 0x04, 1, 2);
    put(data, 0x06, BPDT_HEADER_VERSION_2, 1);
    put(data, 0x18, BPDT_ENTRY_TYPE_NFTP, 4);
    put(data, 0x1C, 0x1000, 4);
    put(data, 0x20, partition.size(), 4);
    return data + partition;
}

// An Intel image whose ME region at 1000h is an IFWI 1.7 layout with the flags given. Its data partition starts
// with a partition table of two entries, FTPR at 2000h and RSTR behind the table, and has a copy of the table
// 1000h behind it when asked for
std::string ifwi17Image(const UINT8 flags, const bool copy)
{
    std::string region(0x5000, '\xFF');
    region.replace(0, 0x1000, std::string(0x1000, '\0'));
    put(region, 0x10, sizeof(IFWI_17_LAYOUT_HEADER) - 0x10, 2);
    put(region, 0x12, flags, 1);
    put(region, 0x18, 0x1000, 4);
    put(region, 0x1C, 0x4000, 4);
    std::string table = meRegionFile(std::string(0x10, '\xFF'), 0x20).substr(0x10, 0x40);
    put(table, 0x04, 2, 4);
    put(table, 0x28, 0x2000, 4);
    table += table.substr(0x20);
    table.replace(0x40, 4, "RSTR");
    put(table, 0x48, 0xF80, 4);
    put(table, 0x4C, 0x18, 4);
    region.replace(0x1000, table.size(), table);
    if (copy)
        region.replace(0x2000, table.size(), table);
    region.replace(0x3000, 0x1000, std::string(0x1000, 'f'));
    std::vector<std::vector<UINT16>> regions;
    regions.push_back(::region(1, 6, 7));
    regions.push_back(::region(2, 1, 5));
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

std::string unpackedCseModule()
{
    std::string data;
    for (UINT32 i = 0; i < 32; i++)
        data += str(usprintf("CSE module line %02u\n", i));
    return padTo(data, 0x300, '\0');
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

// A file holding one CSE partition of a manifest, the metadata of a module and the module itself at 200h. The
// metadata holds the module attributes given, with an uncompressed size of 300h
std::string cseModuleFile(const std::string & module, const UINT8 compression, const UINT8 encryption,
                          const std::string & hash)
{
    const char* const names[] = { "TEST.man", "kernel.met", "kernel" };
    const size_t offsets[] = { 0x60, 0x100, 0x200 };
    const size_t sizes[] = { sizeof(CPD_MANIFEST_HEADER), sizeof(CPD_EXT_MODULE_ATTRIBUTES) + hash.size(),
                             module.size() };
    std::string file(0x1000, '\xFF');
    file.replace(0, 0x200, std::string(0x200, '\0'));
    file.replace(0x00, 4, "$CPD");
    put(file, 0x04, 3, 4);
    put(file, 0x08, 2, 1);
    put(file, 0x09, 1, 1);
    put(file, 0x0A, 0x14, 1);
    file.replace(0x0C, 4, "TEST");
    for (size_t i = 0; i < 3; i++) {
        file.replace(0x14 + 24 * i, std::string(names[i]).size(), names[i]);
        put(file, 0x14 + 24 * i + 12, offsets[i], 4);
        put(file, 0x14 + 24 * i + 16, sizes[i], 4);
    }
    put(file, 0x60 + offsetof(CPD_MANIFEST_HEADER, HeaderLength), sizeof(CPD_MANIFEST_HEADER) / 4, 4);
    put(file, 0x60 + offsetof(CPD_MANIFEST_HEADER, HeaderId), ME_MANIFEST_HEADER_ID, 4);
    put(file, 0x100 + offsetof(CPD_EXT_MODULE_ATTRIBUTES, ExtensionType), CPD_EXT_TYPE_MODULE_ATTRIBUTES, 4);
    put(file, 0x100 + offsetof(CPD_EXT_MODULE_ATTRIBUTES, ExtensionLength), sizes[1], 4);
    put(file, 0x100 + offsetof(CPD_EXT_MODULE_ATTRIBUTES, CompressionType), compression, 1);
    put(file, 0x100 + offsetof(CPD_EXT_MODULE_ATTRIBUTES, Encryption), encryption, 1);
    put(file, 0x100 + offsetof(CPD_EXT_MODULE_ATTRIBUTES, UncompressedSize), 0x300, 4);
    put(file, 0x100 + offsetof(CPD_EXT_MODULE_ATTRIBUTES, CompressedSize), module.size(), 4);
    file.replace(0x100 + sizeof(CPD_EXT_MODULE_ATTRIBUTES), hash.size(), hash);
    file.replace(0x200, module.size(), module);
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

// An entry of an ME 6 to 10 manifest describing a module, whose flags hold its compression in bits 4 to 6
std::string meModuleEntry(const std::string & name, const std::string & unpacked, const UINT32 offset,
                          const size_t packedSize, const UINT8 compression, const size_t entrySize)
{
    std::string entry(entrySize, '\0');
    entry.replace(0x00, 4, "$MME");
    entry.replace(0x04, name.size(), name);
    entry.replace(0x14, SHA256_HASH_SIZE, reversedHash(unpacked, SHA256_HASH_SIZE));
    put(entry, 0x34, 0x20040000, 4);
    put(entry, 0x38, offset, 4);
    put(entry, 0x3C, unpacked.size(), 4);
    put(entry, 0x40, packedSize, 4);
    put(entry, 0x44, 0x1234, 4);
    put(entry, 0x4C, 0x20041000, 4);
    put(entry, 0x50, 0x3C006 | compression << 4, 4);
    put(entry, 0x54, 3, 4);
    return entry;
}

// The code partition of meRegionFile with the modules of ME 6 to 10: two Huffman ones with their chunk table at
// 600h and data at 650h, an LZMA one at 750h and a stored one at 900h. In TXE, entries are longer, LZMA streams
// have three more zero bytes, and no module is a Huffman one
std::string meCodePartition(const bool txe)
{
    const size_t entrySize = txe ? 0x80 : 0x60;
    const std::string stored(0x80, 's');
    std::string lzma = cseModule();
    if (!txe)
        lzma.erase(13, 3);
    std::string entries;
    if (!txe) {
        entries += meModuleEntry("BUP", std::string(0x400, 'b'), 0x600, 0x80, 1, entrySize);
        entries += meModuleEntry("KERNEL", std::string(0x800, 'k'), 0x600, 0x80, 1, entrySize);
    }
    entries += meModuleEntry("HOSTCOMM", unpackedCseModule(), 0x750, lzma.size(), 2, entrySize);
    entries += meModuleEntry("TDT", stored, 0x900, 0, 0, entrySize);
    const UINT32 count = (UINT32)(entries.size() / entrySize);

    std::string versions(0x24, '\0');
    versions.replace(0, 4, "$UPV");
    put(versions, 0x04, 0x24 / 4, 4);
    put(versions, 0x08, 2, 4);
    versions.replace(0x0C, 4, "LOCL");
    put(versions, 0x10, 1, 4);
    versions.replace(0x14, 4, "MDMV");
    put(versions, 0x18, 0x10001, 4);
    std::string sizes = mcpExtension(0, 0) + std::string(0xC, '\0');
    put(sizes, 0x04, 0x44 / 4, 4);
    const size_t sizesOffset = 0x290 + entries.size() + entrySize;
    std::string partition = meManifest("FTPR", entries + std::string(entrySize, '\xFF') + sizes + versions);
    const size_t manifestSize = partition.size();
    put(partition, 0x20, count, 4);

    partition.resize(0x1000, '\xFF');
    if (!txe) {
        std::string table(0x50, '\0');
        table.replace(0, 4, "LLUT");
        put(table, 0x04, 4, 4);
        put(table, 0x08, 0x10D00000, 4);
        put(table, 0x10, 0x100, 4);
        put(table, 0x14, 0x1650, 4);
        put(table, 0x30, 0x400, 4);
        table.replace(0x38, 6, "PCH A0");
        partition.replace(0x600, 0x150, table + std::string(0x100, 'h'));
    }
    partition.replace(0x750, lzma.size(), lzma);
    partition.replace(0x900, stored.size(), stored);

    put(partition, sizesOffset + 0x08, 0x1000 - manifestSize, 4);
    put(partition, sizesOffset + 0x0C, manifestSize, 4);
    put(partition, sizesOffset + 0x10, 0x1000, 4);
    const std::string hash = reversedHash(partition.substr(manifestSize), SHA256_HASH_SIZE);
    partition.replace(sizesOffset + 0x14, hash.size(), std::string(hash.rbegin(), hash.rend()));
    put(partition, sizesOffset + 0x3C, 0x10001, 4);
    return partition;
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
    std::string packed((bits.size() + 7) / 8, '\0');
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

// A Huffman module of two 1000h-byte pages, the first packed as code and the second as data, with the codes of
// ME 11 or ME 12: some symbols, among them those of the longest codewords, then zeros
std::string huffmanModule(const bool me11)
{
    std::string code =
        std::string(17, '0') + std::string(16, '0') + "1" + "1111101" + repeated("1111111", 1361) + "10101111";
    std::string data =
        std::string(17, '0') + std::string(16, '0') + "1" + "1111101" + repeated("1111111", 1361) + "011100010";
    if (me11) {
        code = std::string(15, '0') + "1111101" + repeated("1111111", 1022) + "1111110";
        data = std::string(15, '0') + "1111100" + repeated("1111111", 1022) + "1111110";
    }
    const std::string codePage = packBits(code);
    std::string table(8, '\0');
    put(table, 0, 0x40000000, 4);
    put(table, 4, 0xC0000000 + codePage.size(), 4);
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

// A CSE partition file of the version given, holding a Huffman module with the codes of ME 11 or ME 12 that
// unpacks to the size given. Without metadata, its item runs past its data into FFh bytes
std::string cseHuffmanFile(const std::string & module, const bool me11, const UINT16 major, const UINT16 minor,
                           const bool metadata, const UINT32 size, const UINT8 encryption)
{
    const std::string hash = reversedHash(unpackedHuffmanModule(me11), SHA256_HASH_SIZE);
    std::string file = cseModuleFile(module, CPD_EXT_MODULE_COMPRESSION_TYPE_HUFFMAN, encryption, hash)
        + std::string(0x2000, '\xFF');
    put(file, 0x60 + offsetof(CPD_MANIFEST_HEADER, VersionMajor), major, 2);
    put(file, 0x60 + offsetof(CPD_MANIFEST_HEADER, VersionMinor), minor, 2);
    put(file, 0x100 + offsetof(CPD_EXT_MODULE_ATTRIBUTES, UncompressedSize), size, 4);
    put(file, 0x14 + 24 * 2 + 12, 0x200 | 1U << 25, 4);
    put(file, 0x14 + 24 * 2 + 16, size, 4);
    if (!metadata)
        put(file, 0x14 + 24 + 12, 0, 4);
    return file;
}

// An OBB partition of 5000h bytes: volumes named IBBR at 1000h, OBB at 1800h and NvStorage at 4800h. The files of
// the second one lie at 48h, 460h and 1C78h
std::string obbPartition()
{
    const char* names[] = { "IBBR", "OBB", "NvStorage" };
    const UINT32 offsets[] = { 0x1000, 0x1800, 0x4800 };
    const UINT32 sizes[] = { 0x800, 0x3000, 0x800 };
    std::vector<std::string> files;
    files.push_back(ffsFile(0x41, EFI_FV_FILETYPE_RAW, std::string(0x400, 'a')));
    files.push_back(ffsFile(0x42, EFI_FV_FILETYPE_RAW, std::string(0x1800, 'b')));
    files.push_back(ffsFile(0x43, EFI_FV_FILETYPE_RAW, std::string(0x400, 'c')));

    std::string partition(0x1000, '\xFF');
    partition.replace(0, 0x58, std::string(0x58, '\0'));
    partition.replace(0x00, 4, "$CPD");
    put(partition, 0x04, 3, 4);
    put(partition, 0x08, 1, 1);
    put(partition, 0x09, 1, 1);
    put(partition, 0x0A, 0x10, 1);
    partition.replace(0x0C, 4, "OBBP");
    for (size_t i = 0; i < 3; i++) {
        partition.replace(0x10 + 24 * i, strlen(names[i]), names[i]);
        put(partition, 0x10 + 24 * i + 12, offsets[i], 4);
        put(partition, 0x10 + 24 * i + 16, sizes[i], 4);
        std::vector<std::string> volumeFiles(1, files[i]);
        if (i == 1)
            volumeFiles = files;
        partition += ffsVolume(volumeFiles, sizes[i]);
    }
    return partition;
}

// An $IMD record of the given name, version 5.9.69.0 and value, followed by its properties
std::string imdRecord(const std::string & name, const UINT16 value, const std::string & properties)
{
    std::string record(sizeof(IMD_RECORD), '\0');
    put(record, 0, 2, 1);
    put(record, 1, record.size() + properties.size(), 2);
    record.replace(3, name.size(), name);
    put(record, 0x23, 5, 2);
    put(record, 0x25, 9, 2);
    put(record, 0x27, 69, 2);
    put(record, 0x2D, value, 2);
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
    uLong crc = crc32(0, bytes, 12);
    crc = crc32(crc, bytes + sizeof(IMD_HEADER), (uInt)(directory.size() - sizeof(IMD_HEADER)));
    put(directory, 12, crc, 4);
    std::string image = intelImage(false);
    image.replace(0x1000, 0x1000, directory + std::string(0x1000 - directory.size(), '\xFF'));
    return image;
}
