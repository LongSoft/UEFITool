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

#include <cstdlib>

#include "../../common/bytereader.h"
#include "../../common/crypto/sha2.h"
#include "../../common/formats/amd/amd_efs.h"
#include "../../common/formats/amd/amd_psp_directory.h"
#include "../../common/formats/intel/intel_flash_descriptor.h"
#include "../../common/formats/intel/intel_boot_guard.h"
#include "../../common/formats/intel/intel_bpdt.h"
#include "../../common/formats/intel/intel_fit.h"
#include "../../common/formats/uefi/uefi_acpi.h"
#include "../../common/formats/uefi/uefi_pkcs7.h"
#include "../../common/formats/uefi/uefi_vss.h"
#include "../../common/nvramparser.h"
#include "../../common/parserinvariants.h"
#include "../../common/formats/uefi/uefi_pe.h"
#include "../../common/resolver.h"
#include "../../common/types.h"
#include "../../common/third-party/zlib/zlib.h"
#include "../../common/formats/uefi/uefi_file.h"
#include "../../common/formats/uefi/uefi_section.h"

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

std::string teSection(const UINT64 imageBase, const UINT16 strippedSize, const UINT32 relocationsSize)
{
    std::string te(sizeof(EFI_IMAGE_TE_HEADER), '\0');
    put(te, offsetof(EFI_IMAGE_TE_HEADER, Signature), EFI_IMAGE_TE_SIGNATURE, 2);
    put(te, offsetof(EFI_IMAGE_TE_HEADER, Machine), EFI_IMAGE_FILE_MACHINE_I386, 2);
    put(te, offsetof(EFI_IMAGE_TE_HEADER, StrippedSize), strippedSize, 2);
    put(te, offsetof(EFI_IMAGE_TE_HEADER, ImageBase), imageBase, 8);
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
