/* ffsparser_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Small FFS images built in the test, parsed with and without the brute-force mode.
 */

#include <cstddef>
#include <cstdlib>
#include <string>
#include <vector>

#include "unit_tests.h"
#include "../../common/acpi.h"
#include "../../common/bytereader.h"
#include "../../common/descriptor.h"
#include "../../common/digest/sha2.h"
#include "../../common/digest/sm3.h"
#include "../../common/embeddeddata.h"
#include "../../common/peimage.h"
#include "../../common/ffs.h"
#include "../../common/ffsparser.h"
#include "../../common/guiddatabase.h"
#include "../../common/ffsreport.h"
#include "../../common/intel_fit.h"
#include "../../common/me.h"
#include "../../common/nvram.h"
#include "../../common/parserinvariants.h"
#include "../../common/resolver.h"
#include "../../common/treemodel.h"
#include "../../common/types.h"
#include "../../common/utility.h"
#include "../../common/vendordata.h"
#include "../../common/zlib/zlib.h"

static void put(std::string & bytes, const size_t offset, const UINT64 value, const size_t size)
{
    for (size_t i = 0; i < size; i++)
        bytes[offset + i] = (char)((value >> (8 * i)) & 0xFF);
}

static UByteArray toBytes(const std::string & bytes)
{
    return UByteArray(bytes.data(), (int)bytes.size());
}

static std::string ffsSection(const UINT8 type, const std::string & body)
{
    std::string section(4, '\0');
    put(section, 0, 4 + body.size(), 3);
    section[3] = (char)type;
    return section + body;
}

// A file with the given 16 GUID bytes, a valid header checksum, no data checksum, and the state of a valid
// file for erase polarity 1
static std::string ffsFileWithGuid(const std::string & guid, const UINT8 type, const std::string & body,
                                   const UINT8 attributes = 0)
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

// A file with a GUID of 16 copies of one byte
static std::string ffsFile(const UINT8 guidByte, const UINT8 type, const std::string & body,
                           const UINT8 attributes = 0)
{
    return ffsFileWithGuid(std::string(16, (char)guidByte), type, body, attributes);
}

// A GUIDed section of LZMA compressed data that needs processing, its data right after its 24-byte header
static std::string lzmaSection(const std::string & compressed)
{
    std::string header(20, '\0');
    header.replace(0, 16, std::string(EFI_GUIDED_SECTION_LZMA.constData(), 16));
    put(header, 16, 0x18, 2);
    put(header, 18, EFI_GUIDED_SECTION_PROCESSING_REQUIRED, 2);
    return ffsSection(EFI_SECTION_GUID_DEFINED, header + compressed);
}

// LZMA data with the header EDK2 uses, decompressing to a firmware volume image section that holds an FFSv2
// volume of 1000h bytes with one raw file: GUID 51515151-5151-5151-5151-515151515151, attributes 04h (fixed),
// a body of 16 bytes of 'x'
static const char compressedFixedFile[] =
    "\x5D\x00\x00\x01\x00\x04\x10\x00\x00\x00\x00\x00\x00\x00\x02\x04\x82\x22\xAB\x62\x64\xBE\x4D\xE3"
    "\xA4\x08\x8D\xF8\x22\xA1\xEC\x72\xA7\x63\xD8\x85\xF1\xB3\xAC\xA9\x3D\xB2\xF8\xB6\xA7\x4A\x16\xA0"
    "\x68\x1F\xDC\x2C\xFE\x20\x85\xDF\xD7\x08\xEC\x1B\x19\x4A\xE6\xC1\x0C\xE0\xAD\x9C\xF2\xC1\x9C\xCC"
    "\x45\x23\xA7\xCE\xA4\x58\x9D\x26\x37\x10\x01\x6A\x2F\x56\xC3\x24\xE9\xA0\x47\x8E\x44\xF1\x14\x2B"
    "\xBC\xAF\xD9\x27\x0D\xDE\xFF\xFB\x04\xE4\x00";

// An FFSv2 volume of erase polarity 1 with one block, holding the files at 8-byte steps, of the given size or
// with some free space
static std::string ffsVolume(const std::vector<std::string> & files, const size_t volumeSize = 0)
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

static int countItems(const TreeModel & model, const UINT8 type, const UModelIndex & index = UModelIndex())
{
    int count = index.isValid() && model.type(index) == type ? 1 : 0;
    for (int i = 0; i < model.rowCount(index); i++)
        count += countItems(model, type, model.index(i, 0, index));
    return count;
}

static bool hasMessage(const FfsParser & parser, const std::string & text)
{
    const std::vector<Message> messages = parser.getMessages();
    for (size_t i = 0; i < messages.size(); i++)
        if (str(messages[i].text).find(text) != std::string::npos)
            return true;
    return false;
}

static size_t messageCount(const FfsParser & parser, const std::string & text)
{
    const std::vector<Message> messages = parser.getMessages();
    size_t count = 0;
    for (size_t i = 0; i < messages.size(); i++)
        if (str(messages[i].text).find(text) != std::string::npos)
            count++;
    return count;
}

// The level of the first message with the text, or -1 when there is none
static int messageLevel(const FfsParser & parser, const std::string & text)
{
    const std::vector<Message> messages = parser.getMessages();
    for (size_t i = 0; i < messages.size(); i++)
        if (str(messages[i].text).find(text) != std::string::npos)
            return messages[i].level;
    return -1;
}

// The first item of a type in tree order, or an invalid index
static UModelIndex firstItem(const TreeModel & model, const UINT8 type, const UModelIndex & index = UModelIndex())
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

static std::vector<PIN_RECORD> pinsOf(const TreeModel & model, const UModelIndex & index)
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

static size_t countPins(const TreeModel & model, const UModelIndex & index = UModelIndex())
{
    size_t count = index.isValid() ? pinsOf(model, index).size() : 0;
    for (int i = 0; i < model.rowCount(index); i++)
        count += countPins(model, model.index(i, 0, index));
    return count;
}

// The physical address of an offset in a volume of the given size that ends at 4 GB
static UINT32 topAddress(const size_t size, const size_t offset)
{
    return (UINT32)(0x100000000ULL - size + offset);
}

// A FIT: the header entry, then an entry of the given size for each (address, type)
static std::string fitTable(const std::vector<std::pair<UINT64, UINT8>> & entries, const UINT32 size = 1)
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

// A volume of the given size meant to end at 4 GB: the files from 48h at 8-byte steps, a pad file filling the
// rest, and a volume top file of E8h body bytes at the end, holding the FIT's address 40h before its end
static std::string topVolume(const std::vector<std::string> & files, const UINT32 fitAddress = 0,
                             const size_t size = 0x10000)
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

// The security info of a volume whose FIT lists one startup ACM of header version 4.0, with a header of the given
// size in dwords: 3A0h holds the XMSS key and signature, whose index is 95
static std::string acmV4SecurityInfo(const UINT32 headerSize, FfsParser & parser)
{
    std::string acm(4 * headerSize, '\0');
    put(acm, 0, 2, 2);
    put(acm, 2, 1, 2);
    put(acm, 4, headerSize, 4);
    put(acm, 8, 0x40000, 4);
    put(acm, 0x10, 0x8086, 4);
    put(acm, 0x18, headerSize, 4);
    put(acm, 0x78, 0x60, 4);
    acm.replace(0x80, 0x300, std::string(0x300, '\x11'));
    if (acm.size() >= 0x3C4) {
        acm.replace(0x380, 0x20, std::string(0x20, '\x22'));
        acm.replace(0x3A0, 0x20, std::string(0x20, '\x33'));
        put(acm, 0x3C0, 95, 4);
    }
    std::vector<std::string> files;
    files.push_back(ffsFile(0x47, EFI_FV_FILETYPE_RAW, acm));
    const size_t fitOffset = 0x48 + ((files[0].size() + 7) & ~(size_t)7) + 0x18;
    const std::vector<std::pair<UINT64, UINT8>> entries(
        1, std::make_pair(topAddress(0x10000, 0x60), (UINT8)INTEL_FIT_TYPE_STARTUP_AC_MODULE));
    files.push_back(ffsFile(0x46, EFI_FV_FILETYPE_RAW, fitTable(entries)));
    REQUIRE(parser.parse(toBytes(topVolume(files, topAddress(0x10000, fitOffset)))) == U_SUCCESS);
    return str(parser.getSecurityInfo());
}

TEST_CASE("A version 4.0 ACM header holds an XMSS public key and signature")
{
    TreeModel model;
    FfsParser parser(&model);
    const std::string info = acmV4SecurityInfo(0x3A0, parser);
    CHECK(info.find("ACM XMSS public key root:\n" + std::string(64, '2') + "\n") != std::string::npos);
    CHECK(info.find("ACM XMSS public key seed:\n" + std::string(64, '3') + "\n") != std::string::npos);
    CHECK(info.find("ACM XMSS signature index: 95\n") != std::string::npos);
    CHECK_FALSE(hasMessage(parser, "unknown header version"));
}

TEST_CASE("A version 4.0 ACM header too small for the XMSS fields says so")
{
    TreeModel model;
    FfsParser parser(&model);
    const std::string info = acmV4SecurityInfo(0xE0, parser);
    CHECK(info.find("ACM XMSS") == std::string::npos);
    CHECK(hasMessage(parser, "Intel ACM header of version 00040000h is too small for its XMSS key and signature"));
}

static std::vector<ADDRESS_MAPPING_RECORD> mappingsOf(const TreeModel & model, const UModelIndex & index)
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

TEST_CASE("The second pass records the image's address mapping")
{
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(topVolume(std::vector<std::string>()))) == U_SUCCESS);
    const std::vector<ADDRESS_MAPPING_RECORD> mappings = mappingsOf(model, model.index(0, 0));
    REQUIRE(mappings.size() == 1);
    CHECK(mappings[0].addressDiff == 0x100000000ULL - 0x10000);

    // Without a volume top file, nothing says where the image lies
    TreeModel plainModel;
    FfsParser plainParser(&plainModel);
    std::vector<std::string> files;
    files.push_back(ffsFile(0x41, EFI_FV_FILETYPE_RAW, std::string(16, 'x')));
    REQUIRE(plainParser.parse(toBytes(ffsVolume(files))) == U_SUCCESS);
    CHECK(mappingsOf(plainModel, plainModel.index(0, 0)).empty());
}

TEST_CASE("FIT entries are looked up through the address mapping, the image's first byte included")
{
    std::vector<std::pair<UINT64, UINT8>> entries;
    entries.push_back(std::make_pair(topAddress(0x10000, 0), (UINT8)INTEL_FIT_TYPE_MICROCODE));
    entries.push_back(std::make_pair(topAddress(0x10000, 0x48), (UINT8)INTEL_FIT_TYPE_MICROCODE));
    std::vector<std::string> files;
    files.push_back(ffsFile(0x46, EFI_FV_FILETYPE_RAW, fitTable(entries)));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(topVolume(files, topAddress(0x10000, 0x48 + 0x18)))) == U_SUCCESS);
    const std::vector<std::pair<std::vector<UString>, UModelIndex>> fit = parser.getFitTable();
    REQUIRE(fit.size() == 3);
    const UModelIndex volume = firstItem(model, Types::Volume);
    REQUIRE(volume.isValid());
    CHECK(fit[1].second == volume);
    CHECK(fit[2].second == model.index(0, 0, volume));
    CHECK_FALSE(hasMessage(parser, "not found in the image"));
}

static std::vector<REFERENCE_RECORD> referencesOf(const TreeModel & model, const UModelIndex & index)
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

TEST_CASE("The FIT pointer and the FIT entries are references to their items")
{
    // A data file at 48h with its body at 60h, then the FIT file at 70h with the table in its body at 88h
    std::vector<std::pair<UINT64, UINT8>> entries;
    entries.push_back(std::make_pair(topAddress(0x10000, 0x60), (UINT8)INTEL_FIT_TYPE_BIOS_STARTUP_MODULE));
    std::vector<std::string> files;
    files.push_back(ffsFile(0x41, EFI_FV_FILETYPE_RAW, std::string(16, 'x')));
    files.push_back(ffsFile(0x46, EFI_FV_FILETYPE_RAW, fitTable(entries)));
    const UByteArray image = toBytes(topVolume(files, topAddress(0x10000, 0x88)));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex volume = firstItem(model, Types::Volume);
    REQUIRE(model.rowCount(volume) == 4);
    const UModelIndex dataFile = model.index(0, 0, volume);
    const UModelIndex fitFile = model.index(1, 0, volume);
    const UModelIndex vtf = model.index(3, 0, volume);

    const std::vector<REFERENCE_RECORD> pointer = referencesOf(model, vtf);
    REQUIRE(pointer.size() == 1);
    CHECK(pointer[0].field == 0x18 + 0xE8 - INTEL_FIT_POINTER_OFFSET);
    CHECK(pointer[0].width == 4);
    CHECK(pointer[0].encoding == ReferenceEncodings::PhysicalAddress);
    CHECK(pointer[0].value == topAddress(0x10000, 0x88));
    CHECK(pointer[0].notFound == 0);
    ReferenceTarget target;
    REQUIRE(resolveReference(&model, vtf, pointer[0], target));
    const UModelIndex fit = model.index(0, 0, fitFile);
    CHECK(model.subtype(fit) == Subtypes::FitTable);
    CHECK(target.item == fit);
    CHECK(target.offset == 0);
    CHECK(str(model.info(fit)).find("FIT address: FFFF0088h") != std::string::npos);
    CHECK_FALSE(hasMessage(parser, "FIT table"));

    const UModelIndex fitEntry = model.index(0, 0, fit);
    const std::vector<REFERENCE_RECORD> fitEntries = referencesOf(model, fitEntry);
    REQUIRE(fitEntries.size() == 1);
    CHECK(fitEntries[0].field == 0);
    CHECK(fitEntries[0].width == 8);
    CHECK(fitEntries[0].encoding == ReferenceEncodings::PhysicalAddress);
    CHECK(fitEntries[0].value == topAddress(0x10000, 0x60));
    CHECK(fitEntries[0].notFound == 0);
    REQUIRE(resolveReference(&model, fitEntry, fitEntries[0], target));
    CHECK(target.item == dataFile);
    CHECK(target.offset == 0x18);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

// LZMA data of a raw section that holds a FIT signature, as the code of modules that look for the FIT does
static const char compressedFitSignature[] =
    "\x5D\x00\x00\x01\x00\x44\x00\x00\x00\x00\x00\x00\x00\x00\x22\x00\x2C\x32\x62\x1F\xAB\xB8\x12\xF7"
    "\x01\x41\xC0\x83\x66\x92\x52\xF7\x12\x28\x8C\x9E\xF3\x3B\xEF\x42\x2A\x76\x39\x03\x35\x93\x4B\x97"
    "\xCB\x80\x30\x98\xEC\xCF\xB6\x19\xC4\xE7\xB2\x3F\xB1\xAE\xD5\x66\xEF\x55\x2E\x5F\xE3\x67\xB4\x4E"
    "\xDA\x64\x78\x68\x62\x13\x04\x0C\x2A\x69\xA6\xFF\xF4\xDD\x80\x00";

TEST_CASE("A FIT signature in packed data is no candidate for the FIT")
{
    // Unpacked data has no address that a FIT pointer could hold. The same signature in a raw file has one
    const std::string signature = "_FIT_   " + std::string(0x38, 'x');
    const std::string files[] = {
        ffsFile(0x46, EFI_FV_FILETYPE_FREEFORM,
                lzmaSection(std::string(compressedFitSignature, sizeof(compressedFitSignature) - 1))),
        ffsFile(0x46, EFI_FV_FILETYPE_RAW, signature)
    };
    for (size_t i = 0; i < 2; i++) {
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(topVolume(std::vector<std::string>(1, files[i])))) == U_SUCCESS);
        CHECK(hasMessage(parser, "FIT table candidate found") == (i == 1));
        bool unpacked = false;
        for (int j = 0; i == 0 && j < model.rowCount(model.index(0, 0)); j++)
            unpacked = unpacked || countItems(model, Types::Section, model.index(j, 0, model.index(0, 0))) == 2;
        CHECK(unpacked == (i == 0));
    }
}

TEST_CASE("A FIT entry outside the image is a reference that leads nowhere, and says so")
{
    // Below the image, above 4 GB, an unused entry, and a placeholder; the FIT file is at 48h
    std::vector<std::pair<UINT64, UINT8>> entries;
    entries.push_back(std::make_pair(0x100000000ULL - 0x20000, (UINT8)INTEL_FIT_TYPE_MICROCODE));
    entries.push_back(std::make_pair(0x100001000ULL, (UINT8)INTEL_FIT_TYPE_BIOS_STARTUP_MODULE));
    entries.push_back(std::make_pair(0ULL, (UINT8)INTEL_FIT_TYPE_EMPTY));
    entries.push_back(std::make_pair(0xFFFFFFFFULL, (UINT8)INTEL_FIT_TYPE_MICROCODE));
    std::vector<std::string> files;
    files.push_back(ffsFile(0x46, EFI_FV_FILETYPE_RAW, fitTable(entries)));
    const UByteArray image = toBytes(topVolume(files, topAddress(0x10000, 0x48 + 0x18)));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex fit = firstItem(model, Types::DirectoryTable);
    REQUIRE(model.rowCount(fit) == 4);
    const UINT64 values[] = { 0x100000000ULL - 0x20000, 0x100001000ULL };
    for (int i = 0; i < 2; i++) {
        CAPTURE(i);
        const std::vector<REFERENCE_RECORD> references = referencesOf(model, model.index(i, 0, fit));
        REQUIRE(references.size() == 1);
        CHECK(references[0].field == 0);
        CHECK(references[0].value == values[i]);
        CHECK(references[0].notFound == 1);
    }
    // The unused entry and the placeholder hold no reference
    CHECK(referencesOf(model, model.index(2, 0, fit)).empty());
    CHECK(referencesOf(model, model.index(3, 0, fit)).empty());
    CHECK(hasMessage(parser, "FIT entry #1 of type 01h points to 00000000FFFE0000h, outside of the opened image"));
    CHECK(hasMessage(parser, "FIT entry #2 of type 07h points to 0000000100001000h, outside of the opened image"));
    CHECK(messageCount(parser, "outside of the opened image") == 2);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("A FIT with more entries than an item holds records for pins the FIT's item and says so")
{
    const std::vector<std::pair<UINT64, UINT8>> entries(
        5000, std::make_pair((UINT64)topAddress(0x20000, 0x60), (UINT8)INTEL_FIT_TYPE_BIOS_STARTUP_MODULE));
    std::vector<std::string> files;
    files.push_back(ffsFile(0x41, EFI_FV_FILETYPE_RAW, std::string(16, 'x')));
    files.push_back(ffsFile(0x46, EFI_FV_FILETYPE_RAW, fitTable(entries)));
    const UByteArray image = toBytes(topVolume(files, topAddress(0x20000, 0x88), 0x20000));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex fitFile = model.index(1, 0, firstItem(model, Types::Volume));
    CHECK(model.recordCount(fitFile) == MAX_ITEM_RECORDS);
    const std::vector<ItemRecord> records = model.records(fitFile);
    REQUIRE(!records.empty());
    REQUIRE(records.back().kind == RecordKinds::Pin);
    PIN_RECORD pinRecord = { };
    REQUIRE(ByteReader(records.back().data).read(0, pinRecord));
    CHECK(pinRecord.reason == PinReasons::NotUnderstood);
    CHECK(pinRecord.detail == NotUnderstoodCauses::RecordsDropped);
    CHECK(messageCount(parser, "too many records for one item") == 1);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("A FIT pointer at the end of the image goes on the item holding all of it")
{
    // The volume ends two bytes into the pointer 40h before the image's end: its last two bytes hold the low half,
    // the data after it the high half. The FIT file is at 70h, its table at 88h
    const size_t imageSize = 0x10000 + 0x3E;
    const UINT64 imageEndDiff = 0x100000000ULL - imageSize;
    std::vector<std::pair<UINT64, UINT8>> entries;
    entries.push_back(std::make_pair(imageEndDiff + 0x60, (UINT8)INTEL_FIT_TYPE_BIOS_STARTUP_MODULE));
    std::vector<std::string> files;
    files.push_back(ffsFile(0x41, EFI_FV_FILETYPE_RAW, std::string(16, 'x')));
    files.push_back(ffsFile(0x46, EFI_FV_FILETYPE_RAW, fitTable(entries)));
    std::string volume = topVolume(files);
    const UINT32 fitAddress = (UINT32)(imageEndDiff + 0x88);
    put(volume, volume.size() - 2, fitAddress & 0xFFFF, 2);
    std::string tail(0x3E, '\x5A');
    put(tail, 0, fitAddress >> 16, 2);
    const UByteArray image = toBytes(volume + tail);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    REQUIRE(hasMessage(parser, "the image ends at 4 GB"));
    const UModelIndex root = model.index(0, 0);
    const std::vector<REFERENCE_RECORD> pointer = referencesOf(model, root);
    REQUIRE(pointer.size() == 1);
    CHECK(pointer[0].field == imageSize - INTEL_FIT_POINTER_OFFSET);
    CHECK(pointer[0].value == fitAddress);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

// A GUIDed section of zlib compressed data, behind the 100h-byte header of AMD's zlib sections
static std::string zlibSection(const std::string & payload)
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

// An entry of a vendor hash file: the SHA-256 hash, then the address and size of the bytes it covers
static std::string hashEntry(const std::string & hash, const UINT32 base, const UINT32 size)
{
    std::string entry = hash + std::string(8, '\0');
    put(entry, hash.size(), base, 4);
    put(entry, hash.size() + 4, size, 4);
    return entry;
}

// An AMI hash file holding the entries in a raw section, compressed or not
static std::string amiHashFile(const std::string & entries, const bool compressed)
{
    const std::string section = ffsSection(EFI_SECTION_RAW, entries);
    return ffsFileWithGuid(std::string(PROTECTED_RANGE_VENDOR_HASH_FILE_GUID_AMI.constData(), 16),
                           EFI_FV_FILETYPE_FREEFORM, compressed ? zlibSection(section) : section);
}

// Two AMI v2 entries for the 16 body bytes of a data file at 48h: the right hash, then a wrong one
static std::vector<std::string> amiV2HashedFiles(const bool compressed)
{
    const std::string data(16, 'x');
    UINT8 digest[SHA256_HASH_SIZE];
    sha256(data.data(), (unsigned long)data.size(), digest);
    const std::string good(reinterpret_cast<const char*>(digest), SHA256_HASH_SIZE);
    const std::string entries = hashEntry(good, topAddress(0x10000, 0x60), 0x10)
        + hashEntry(std::string(SHA256_HASH_SIZE, '\x5A'), topAddress(0x10000, 0x60), 0x10);
    std::vector<std::string> files;
    files.push_back(ffsFile(0x41, EFI_FV_FILETYPE_RAW, data));
    files.push_back(amiHashFile(entries, compressed));
    return files;
}

static std::vector<COVERAGE_RECORD> coverageOf(const TreeModel & model, const UModelIndex & index)
{
    std::vector<COVERAGE_RECORD> coverage;
    const std::vector<ItemRecord> found = model.records(index, RecordKinds::Coverage);
    for (size_t i = 0; i < found.size(); i++) {
        COVERAGE_RECORD coverageRecord = { };
        if (ByteReader(found[i].data).read(0, coverageRecord))
            coverage.push_back(coverageRecord);
    }
    return coverage;
}

static size_t countCoverage(const TreeModel & model, const UModelIndex & index)
{
    size_t count = model.records(index, RecordKinds::Coverage).size();
    for (int i = 0; i < model.rowCount(index); i++)
        count += countCoverage(model, model.index(i, 0, index));
    return count;
}

TEST_CASE("An AMI v2 hash file records the bytes each of its hashes covers")
{
    const UByteArray image = toBytes(topVolume(amiV2HashedFiles(false)));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex hashFile = model.index(1, 0, firstItem(model, Types::Volume));
    REQUIRE(model.rowCount(hashFile) == 1);
    const std::vector<COVERAGE_RECORD> coverage = coverageOf(model, model.index(0, 0, hashFile));
    REQUIRE(coverage.size() == 2);
    for (size_t i = 0; i < coverage.size(); i++) {
        CHECK(coverage[i].check == CoverageChecks::AmiV2);
        CHECK(coverage[i].algorithm == TCG_HASH_ALGORITHM_ID_SHA256);
        CHECK(coverage[i].offset == 0x60);
        CHECK(coverage[i].size == 0x10);
    }
    CHECK(coverage[0].verdict == CoverageVerdicts::Valid);
    CHECK(coverage[1].verdict == CoverageVerdicts::Invalid);
    CHECK(coverage[0].group != coverage[1].group);
    CHECK(hasMessage(parser, "AMI v2 protected range [60h:70h] hash mismatch"));
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("A hash file in decompressed data records no coverage and says so")
{
    const UByteArray image = toBytes(topVolume(amiV2HashedFiles(true)));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(hasMessage(parser, "AMI v2 protected range [60h:70h] hash mismatch"));
    CHECK(countCoverage(model, model.index(0, 0)) == 0);
    CHECK(messageCount(parser, "the AMI v2 digest is held in decompressed data") == 1);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("The AMI hash files of other volumes are read in the v2 layout")
{
    const UByteArray guids[] = { PROTECTED_RANGE_VENDOR_HASH_FILE_GUID_AMI_VOLUMES,
                                 PROTECTED_RANGE_VENDOR_HASH_FILE_GUID_AMI_VOLUMES2 };
    for (size_t g = 0; g < sizeof(guids) / sizeof(guids[0]); g++) {
        const std::string data(16, 'x');
        UINT8 digest[SHA256_HASH_SIZE];
        sha256(data.data(), (unsigned long)data.size(), digest);
        const std::string entries = hashEntry(std::string(reinterpret_cast<const char*>(digest), SHA256_HASH_SIZE),
                                              topAddress(0x10000, 0x60), 0x10)
            + hashEntry(std::string(SHA256_HASH_SIZE, '\x5A'), topAddress(0x10000, 0x60), 0x10);
        std::vector<std::string> files;
        files.push_back(ffsFile(0x41, EFI_FV_FILETYPE_RAW, data));
        files.push_back(ffsFileWithGuid(std::string(guids[g].constData(), 16), EFI_FV_FILETYPE_FREEFORM,
                                        ffsSection(EFI_SECTION_RAW, entries)));
        const UByteArray image = toBytes(topVolume(files));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex hashFile = model.index(1, 0, firstItem(model, Types::Volume));
        CHECK(model.text(hashFile) == UString("AMI v2 protected ranges hash file"));
        const std::vector<COVERAGE_RECORD> coverage = coverageOf(model, model.index(0, 0, hashFile));
        REQUIRE(coverage.size() == 2);
        CHECK(coverage[0].check == CoverageChecks::AmiV2);
        CHECK(coverage[0].verdict == CoverageVerdicts::Valid);
        CHECK(coverage[1].verdict == CoverageVerdicts::Invalid);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

// A volume holding a DXE core at offset 0, with its files ending at 400h, then a volume ending at 4 GB with
// an AMI v1 hash file of a wrong hash over the given size
static UByteArray amiV1Image(const UINT32 hashedSize)
{
    const std::string dxeCore =
        ffsFileWithGuid(std::string(EFI_DXE_CORE_GUID.constData(), 16), EFI_FV_FILETYPE_DXE_CORE,
                        ffsSection(EFI_SECTION_RAW, std::string(0x400 - 0x48 - 0x18 - 4, 'd')));
    std::string hashFile = std::string(SHA256_HASH_SIZE, '\x5A') + std::string(4, '\0');
    put(hashFile, SHA256_HASH_SIZE, hashedSize, 4);
    std::vector<std::string> files;
    files.push_back(amiHashFile(hashFile, false));
    return toBytes(ffsVolume(std::vector<std::string>(1, dxeCore), 0x1000) + topVolume(files));
}

TEST_CASE("An AMI v1 mismatch says when the volume's files end elsewhere than the hashed size")
{
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(amiV1Image(0x800)) == U_SUCCESS);
    CHECK(hasMessage(parser,
                     "AMI v1 protected range [0h:800h] hash mismatch, opened image may refuse to boot, "
                     "the files of the volume end at 400h"));

    TreeModel sameModel;
    FfsParser sameParser(&sameModel);
    REQUIRE(sameParser.parse(amiV1Image(0x400)) == U_SUCCESS);
    CHECK(
        hasMessage(sameParser, "AMI v1 protected range [0h:400h] hash mismatch, opened image may refuse to boot"));
    CHECK_FALSE(hasMessage(sameParser, "the files of the volume end at"));
}

TEST_CASE("An AMI hash file of FFh only is not filled in")
{
    std::vector<std::string> files;
    files.push_back(amiHashFile(std::string(80, '\xFF'), false));
    const UByteArray image = toBytes(topVolume(files));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex hashFile = model.index(0, 0, firstItem(model, Types::Volume));
    CHECK(model.text(hashFile) == UString("AMI protected ranges hash file, not filled in"));
    CHECK(parser.getSecurityInfo().contains("is not filled in"));
    CHECK_FALSE(parser.getSecurityInfo().contains("Address: FFFFFFFFh"));
    CHECK(countCoverage(model, model.index(0, 0)) == 0);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("An 80-byte AMI hash file whose second segment base is 0 and whose end is FFh is v3")
{
    // The hash, three segment bases and sizes, the nested volume's base and size, and 16 bytes of FFh
    const std::string data(16, 'x');
    UINT8 digest[SHA256_HASH_SIZE];
    sha256(data.data(), (unsigned long)data.size(), digest);
    std::string hashFile = std::string(reinterpret_cast<const char*>(digest), SHA256_HASH_SIZE)
        + std::string(32, '\0')
        + std::string(16, '\xFF');
    put(hashFile, 32, topAddress(0x10000, 0x60), 4);
    put(hashFile, 44, 0x10, 4);
    put(hashFile, 56, 0xFFFFFFFF, 4);
    std::vector<std::string> files;
    files.push_back(ffsFile(0x41, EFI_FV_FILETYPE_RAW, data));
    files.push_back(amiHashFile(hashFile, false));
    const UByteArray image = toBytes(topVolume(files));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex hashFileIndex = model.index(1, 0, firstItem(model, Types::Volume));
    CHECK(model.text(hashFileIndex) == UString("AMI v3 protected ranges hash file"));
    const std::vector<COVERAGE_RECORD> coverage = coverageOf(model, model.index(0, 0, hashFileIndex));
    REQUIRE(coverage.size() == 1);
    CHECK(coverage[0].check == CoverageChecks::AmiV3);
    CHECK(coverage[0].offset == 0x60);
    CHECK(coverage[0].size == 0x10);
    CHECK(coverage[0].verdict == CoverageVerdicts::Valid);
    CHECK_FALSE(hasMessage(parser, "AMI v2"));
    CHECK(ParserInvariants(&model).verify(image).empty());
}

// A Phoenix flash map of areas given as (offset, size) in the flash image
static std::string phoenixFlashMap(const std::vector<std::pair<UINT32, UINT32>> & areas)
{
    std::string map = std::string("_FLASH_MAP") + std::string(6, '\0');
    put(map, 10, areas.size(), 2);
    for (size_t i = 0; i < areas.size(); i++) {
        std::string entry = std::string(16, 'G') + std::string(20, '\0');
        put(entry, 28, areas[i].second, 4);
        put(entry, 32, areas[i].first, 4);
        map += entry;
    }
    return map;
}

// The files of a volume that starts a flash image: a data file with 16 body bytes at 60h, a file holding the
// flash maps, and a Phoenix hash file of one entry for the data, at 60h or the offset given, of a SHA-256 or
// SHA-384 hash
static std::vector<std::string> phoenixFiles(const std::string & maps, const bool sha384Entry = false,
                                             const UINT32 dataOffset = 0x60)
{
    const std::string data(16, 'x');
    UINT8 digest[SHA384_HASH_SIZE];
    if (sha384Entry)
        sha384(data.data(), (unsigned long)data.size(), digest);
    else
        sha256(data.data(), (unsigned long)data.size(), digest);
    std::string table = std::string("$HASHTBL") + std::string(4, '\0');
    put(table, 8, 1, 4);
    table += hashEntry(
        std::string(reinterpret_cast<const char*>(digest), sha384Entry ? SHA384_HASH_SIZE : SHA256_HASH_SIZE),
        dataOffset, 0x10);
    std::vector<std::string> files;
    files.push_back(ffsFile(0x41, EFI_FV_FILETYPE_RAW, data));
    files.push_back(ffsFile(0x42, EFI_FV_FILETYPE_RAW, maps));
    files.push_back(ffsFileWithGuid(std::string(PROTECTED_RANGE_VENDOR_HASH_FILE_GUID_PHOENIX.constData(), 16),
                                    EFI_FV_FILETYPE_RAW, table));
    return files;
}

// FFh padding of 1000h, then a flash image of 10000h: a volume ending at 4 GB with the files above. The bytes
// given follow the flash image
static UByteArray phoenixImage(const std::string & maps, const std::string & after = std::string(),
                               const bool sha384Entry = false, const UINT32 dataOffset = 0x60)
{
    return toBytes(std::string(0x1000, '\xFF') + topVolume(phoenixFiles(maps, sha384Entry, dataOffset)) + after);
}

// An Intel microcode update of the given data and total size with a right checksum
static std::string microcodeUpdate(const UINT32 dataSize, const UINT32 totalSize)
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

// A microcode update as above, then FFh up to 1000h and an empty volume
static UByteArray microcodeImage(const UINT32 dataSize, const UINT32 totalSize)
{
    const std::string update = microcodeUpdate(dataSize, totalSize);
    return toBytes(update + std::string(0x1000 - update.size(), '\xFF') + ffsVolume(std::vector<std::string>()));
}

TEST_CASE("A volume that holds nothing but its header is an empty volume")
{
    // The extended header at 60h names the volume, and both headers fill its 78h bytes
    std::string empty = ffsVolume(std::vector<std::string>(), 0x78);
    put(empty, 0x34, 0x60, 2);
    empty.replace(0x60, 16, std::string(16, 'V'));
    put(empty, 0x70, 0x14, 4);
    put(empty, 0x32, 0, 2);
    UINT16 sum = 0;
    for (size_t i = 0; i < 0x48; i += 2)
        sum = (UINT16)(sum + (UINT8)empty[i] + ((UINT8)empty[i + 1] << 8));
    put(empty, 0x32, (UINT16)(0x10000 - sum), 2);

    const UByteArray image = toBytes(ffsVolume(std::vector<std::string>(), 0x1000) + empty);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex volume = model.findByBase(0x1000);
    CHECK(model.type(volume) == Types::Volume);
    CHECK(model.header(volume).size() == 0x78);
    CHECK(model.hasEmptyBody(volume));
    CHECK(model.name(volume) == guidToUString(readUnaligned(reinterpret_cast<const EFI_GUID*>(&empty[0x60]))));
    CHECK_FALSE(hasMessage(parser, "volume header parsing failed"));
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("The data of a pad file is searched for items like any other raw area")
{
    const std::string update = microcodeUpdate(0x3D0, 0x400);
    const std::string data = std::string(8, '\x5A') + update + std::string(8, '\x3C');
    std::vector<std::string> files;
    files.push_back(ffsFile(0x22, EFI_FV_FILETYPE_PAD, std::string(0x20, '\xFF') + data));
    files.push_back(ffsFile(0x33, EFI_FV_FILETYPE_PAD, std::string(0x40, '\x5A')));
    const UByteArray image = toBytes(ffsVolume(files, 0x1000));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);

    // Free space, then the data with the update between two paddings
    const UModelIndex volume = firstItem(model, Types::Volume);
    const UModelIndex padFile = model.index(0, 0, volume);
    REQUIRE(model.rowCount(padFile) == 2);
    const UModelIndex dataItem = model.index(1, 0, padFile);
    CHECK(model.name(dataItem) == UString("Non-UEFI data"));
    CHECK(model.body(dataItem) == toBytes(data));
    REQUIRE(model.rowCount(dataItem) == 3);
    CHECK(model.type(model.index(0, 0, dataItem)) == Types::Padding);
    CHECK(model.type(model.index(1, 0, dataItem)) == Types::IntelMicrocode);
    CHECK(model.type(model.index(2, 0, dataItem)) == Types::Padding);

    // Data with no known item in it stays one item
    const UModelIndex otherFile = model.index(1, 0, volume);
    REQUIRE(model.rowCount(otherFile) == 1);
    CHECK(model.rowCount(model.index(0, 0, otherFile)) == 0);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("An Intel microcode update's total size is a multiple of 400h")
{
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(microcodeImage(0x3D0, 0x400)) == U_SUCCESS);
    CHECK(countItems(model, Types::IntelMicrocode) == 1);

    // A block that looks like an update of 40h bytes is none
    TreeModel smallModel;
    FfsParser smallParser(&smallModel);
    REQUIRE(smallParser.parse(microcodeImage(0x10, 0x40)) == U_SUCCESS);
    CHECK(countItems(smallModel, Types::IntelMicrocode) == 0);
}

TEST_CASE("Phoenix hash file ranges count from the flash image the flash map sizes")
{
    // A stray signature with no entries is no map
    std::vector<std::pair<UINT32, UINT32>> areas(1, std::make_pair(0u, 0x10000u));
    const UByteArray image =
        phoenixImage(phoenixFlashMap(areas) + std::string("_FLASH_MAP") + std::string(6, '\0'));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex hashFile = model.index(2, 0, firstItem(model, Types::Volume));
    const std::vector<COVERAGE_RECORD> coverage = coverageOf(model, hashFile);
    REQUIRE(coverage.size() == 1);
    CHECK(coverage[0].offset == 0x1060);
    CHECK(coverage[0].verdict == CoverageVerdicts::Valid);
    CHECK_FALSE(hasMessage(parser, "Phoenix protected range"));
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("A Phoenix flash image ends with the last VTF of its container, whatever follows it")
{
    std::vector<std::pair<UINT32, UINT32>> areas(1, std::make_pair(0u, 0x10000u));
    const UByteArray image = phoenixImage(phoenixFlashMap(areas), std::string(0x1000, 'p'));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const std::vector<COVERAGE_RECORD> coverage =
        coverageOf(model, model.index(2, 0, firstItem(model, Types::Volume)));
    REQUIRE(coverage.size() == 1);
    CHECK(coverage[0].offset == 0x1060);
    CHECK(coverage[0].verdict == CoverageVerdicts::Valid);
    CHECK_FALSE(hasMessage(parser, "Phoenix protected range"));
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("A Phoenix flash image whose start is cut off has its ranges counted from before the image")
{
    // The flash image of 12000h ends with the VTF at 11000h, so its first 1000h bytes are not in the image
    std::vector<std::pair<UINT32, UINT32>> areas(1, std::make_pair(0u, 0x12000u));
    const std::string after(0x2000, 'p');
    const UByteArray image = phoenixImage(phoenixFlashMap(areas), after, false, 0x2060);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const std::vector<COVERAGE_RECORD> coverage =
        coverageOf(model, model.index(2, 0, firstItem(model, Types::Volume)));
    REQUIRE(coverage.size() == 1);
    CHECK(coverage[0].offset == 0x1060);
    CHECK(coverage[0].verdict == CoverageVerdicts::Valid);
    CHECK_FALSE(hasMessage(parser, "Phoenix protected range"));
    CHECK(ParserInvariants(&model).verify(image).empty());

    // A range in the part cut off has no bytes to check
    const UByteArray cutImage = phoenixImage(phoenixFlashMap(areas), after, false, 0x60);
    TreeModel cutModel;
    FfsParser cutParser(&cutModel);
    REQUIRE(cutParser.parse(cutImage) == U_SUCCESS);
    CHECK(coverageOf(cutModel, cutModel.index(2, 0, firstItem(cutModel, Types::Volume))).empty());
    CHECK(hasMessage(cutParser, "is outside of the opened image, its hash can't be verified"));
    CHECK_FALSE(hasMessage(cutParser, "hash mismatch"));
}

TEST_CASE("Phoenix hash file entries hold SHA-384 hashes when only that layout puts their ranges in the image")
{
    std::vector<std::pair<UINT32, UINT32>> areas(1, std::make_pair(0u, 0x10000u));
    const UByteArray image = phoenixImage(phoenixFlashMap(areas), std::string(), true);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const std::vector<COVERAGE_RECORD> coverage =
        coverageOf(model, model.index(2, 0, firstItem(model, Types::Volume)));
    REQUIRE(coverage.size() == 1);
    CHECK(coverage[0].offset == 0x1060);
    CHECK(coverage[0].algorithm == TCG_HASH_ALGORITHM_ID_SHA384);
    CHECK(coverage[0].verdict == CoverageVerdicts::Valid);
    CHECK_FALSE(hasMessage(parser, "Phoenix protected range"));
    CHECK(ParserInvariants(&model).verify(image).empty());
}

// A volume of a Phoenix hash file that states the size of its table as its own, so the last 18h bytes of the table
// lie after it. The table has an entry for the 10h bytes of the data file at 60h, and one holding the hash given
// for as many bytes at the offset given
static std::string phoenixShortFileVolume(const bool sha384Entries, const std::string & secondHash,
                                          const UINT32 secondOffset = 0x60)
{
    std::vector<std::pair<UINT32, UINT32>> areas(1, std::make_pair(0u, 0x10000u));
    std::vector<std::string> files = phoenixFiles(phoenixFlashMap(areas), sha384Entries);
    std::string & file = files[2];
    put(file, sizeof(EFI_FFS_FILE_HEADER) + 8, 2, 4);
    file += hashEntry(secondHash, secondOffset, 0x10);
    const UINT32 tableSize = (UINT32)(file.size() - sizeof(EFI_FFS_FILE_HEADER));
    put(file, 0x14, tableSize, 3);
    file[0x10] = 0;
    UINT8 sum = 0;
    for (size_t i = 0; i < 0x17; i++)
        sum = (UINT8)(sum + (i == 0x11 ? 0 : (UINT8)file[i]));
    file[0x10] = (char)(0x100 - sum);
    return ffsVolume(files, 0x10000);
}

TEST_CASE("A Phoenix hash file that states the size of its table as its own holds the whole table")
{
    for (int sha384Entries = 0; sha384Entries < 2; sha384Entries++) {
        CAPTURE(sha384Entries);
        // The second entry holds the hash of 10h bytes of FFh, which its range isn't
        const std::string empty(0x10, '\xFF');
        UINT8 digest[SHA384_HASH_SIZE];
        if (sha384Entries)
            sha384(empty.data(), (unsigned long)empty.size(), digest);
        else
            sha256(empty.data(), (unsigned long)empty.size(), digest);
        const size_t hashSize = sha384Entries ? SHA384_HASH_SIZE : SHA256_HASH_SIZE;
        const std::string emptyHash(reinterpret_cast<const char*>(digest), hashSize);
        const UINT32 tableSize = (UINT32)(12 + 2 * (hashSize + 8));

        const UByteArray image = toBytes(phoenixShortFileVolume(sha384Entries != 0, emptyHash, 0x50));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex volume = firstItem(model, Types::Volume);
        const UModelIndex hashFile = model.index(2, 0, volume);
        CHECK(model.body(hashFile).size() == (int)tableSize);
        CHECK(hasMessage(parser,
                         str(usprintf("Phoenix protected ranges hash file states the size of its table, "
                                      "%Xh, as its own, which is %Xh",
                                      tableSize, tableSize + 0x18))
                             .c_str()));
        CHECK_FALSE(hasMessage(parser, "file header parsing failed"));
        CHECK_FALSE(hasMessage(parser, "unknown or corrupted Phoenix"));
        REQUIRE(model.rowCount(volume) == 4);
        CHECK(model.type(model.index(3, 0, volume)) == Types::FreeSpace);

        const std::vector<COVERAGE_RECORD> coverage = coverageOf(model, hashFile);
        REQUIRE(coverage.size() == 2);
        CHECK(coverage[0].verdict == CoverageVerdicts::Valid);
        CHECK(coverage[1].verdict == CoverageVerdicts::Invalid);
        CHECK(hasMessage(parser,
                         "Phoenix protected range [50h:60h] isn't empty, but its hash is the one of an "
                         "empty range"));
        CHECK_FALSE(hasMessage(parser, "hash mismatch"));
        CHECK(ParserInvariants(&model).verify(image).empty());

        // Any other hash is a mismatch
        TreeModel otherModel;
        FfsParser otherParser(&otherModel);
        REQUIRE(otherParser.parse(toBytes(phoenixShortFileVolume(sha384Entries != 0, std::string(hashSize, 'h'))))
                == U_SUCCESS);
        CHECK(hasMessage(otherParser, "Phoenix protected range [60h:70h] hash mismatch"));
        CHECK_FALSE(hasMessage(otherParser, "empty range"));

        // The entry before this one proves the range, so it isn't reported
        TreeModel twiceModel;
        FfsParser twiceParser(&twiceModel);
        REQUIRE(twiceParser.parse(toBytes(phoenixShortFileVolume(sha384Entries != 0, emptyHash))) == U_SUCCESS);
        CHECK_FALSE(hasMessage(twiceParser, "Phoenix protected range ["));
    }
}

TEST_CASE("Phoenix hash file entries whose ranges fit no layout are checked in none")
{
    std::string table = std::string("$HASHTBL") + std::string(4, '\0');
    put(table, 8, 1, 4);
    table += hashEntry(std::string(SHA256_HASH_SIZE, 'h'), 0x7FFFFFF0, 0x10);
    std::vector<std::string> files;
    files.push_back(ffsFileWithGuid(std::string(PROTECTED_RANGE_VENDOR_HASH_FILE_GUID_PHOENIX.constData(), 16),
                                    EFI_FV_FILETYPE_RAW, table));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(topVolume(files))) == U_SUCCESS);
    CHECK(hasMessage(parser,
                     "Phoenix protected ranges hash file entries fit neither the SHA-256 nor the SHA-384 layout, "
                     "no hash is checked"));
    CHECK(coverageOf(model, model.index(0, 0, firstItem(model, Types::Volume))).empty());
    CHECK_FALSE(hasMessage(parser, "hash mismatch"));

    // A table whose count runs past the end of the file holds no whole layout
    put(table, 8, 3, 4);
    files[0] = ffsFileWithGuid(std::string(PROTECTED_RANGE_VENDOR_HASH_FILE_GUID_PHOENIX.constData(), 16),
                               EFI_FV_FILETYPE_RAW, table);
    TreeModel longModel;
    FfsParser longParser(&longModel);
    REQUIRE(longParser.parse(toBytes(topVolume(files))) == U_SUCCESS);
    CHECK(hasMessage(longParser, "unknown or corrupted Phoenix protected ranges hash file"));
}

TEST_CASE("Phoenix flash maps that disagree on the flash image size give no base")
{
    std::vector<std::pair<UINT32, UINT32>> whole(1, std::make_pair(0u, 0x10000u));
    std::vector<std::pair<UINT32, UINT32>> half(1, std::make_pair(0u, 0x8000u));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(phoenixImage(phoenixFlashMap(whole) + phoenixFlashMap(half))) == U_SUCCESS);
    const std::vector<COVERAGE_RECORD> coverage =
        coverageOf(model, model.index(2, 0, firstItem(model, Types::Volume)));
    REQUIRE(coverage.size() == 1);
    CHECK(coverage[0].offset == 0x60);
    CHECK(hasMessage(parser, "Phoenix protected range [60h:70h] hash mismatch"));
}

TEST_CASE("Two AMI v3 hash files are checked apart")
{
    // A hash file and its backup copy, each with one segment over the data file
    const std::string data(16, 'x');
    UINT8 digest[SHA256_HASH_SIZE];
    sha256(data.data(), (unsigned long)data.size(), digest);
    std::string hashFile = std::string(reinterpret_cast<const char*>(digest), SHA256_HASH_SIZE)
        + std::string(32, '\0')
        + std::string(16, '\xFF');
    put(hashFile, 32, topAddress(0x10000, 0x60), 4);
    put(hashFile, 44, 0x10, 4);
    std::vector<std::string> files;
    files.push_back(ffsFile(0x41, EFI_FV_FILETYPE_RAW, data));
    files.push_back(amiHashFile(hashFile, false));
    files.push_back(amiHashFile(hashFile, false));
    const UByteArray image = toBytes(topVolume(files));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex volume = firstItem(model, Types::Volume);
    for (int f = 1; f <= 2; f++) {
        const std::vector<COVERAGE_RECORD> coverage =
            coverageOf(model, model.index(0, 0, model.index(f, 0, volume)));
        REQUIRE(coverage.size() == 1);
        CHECK(coverage[0].verdict == CoverageVerdicts::Valid);
    }
    CHECK_FALSE(hasMessage(parser, "AMI v3 protected ranges hash mismatch"));
    CHECK(ParserInvariants(&model).verify(image).empty());
}

// A Boot Guard v1 Boot Policy of one IBBS element: no post-IBB digest, the SHA-256 digest of the IBB, and the
// IBB segments, each an address and a size
static std::string bootPolicy(const std::string & ibbDigest,
                              const std::vector<std::pair<UINT32, UINT32>> & segments)
{
    std::string policy = std::string("__ACBP__") + std::string(8, '\0');
    policy[8] = 0x10;
    put(policy, 14, 0x10, 2);
    std::string ibbs = std::string("__IBBS__") + std::string(125 + 12 * segments.size(), '\0');
    ibbs[8] = 1;
    put(ibbs, 56, TCG_HASH_ALGORITHM_ID_SHA256, 2);
    put(ibbs, 96, TCG_HASH_ALGORITHM_ID_SHA256, 2);
    put(ibbs, 98, SHA256_HASH_SIZE, 2);
    ibbs.replace(100, SHA256_HASH_SIZE, ibbDigest);
    ibbs[132] = (char)segments.size();
    for (size_t i = 0; i < segments.size(); i++) {
        put(ibbs, 133 + 12 * i + 4, segments[i].first, 4);
        put(ibbs, 133 + 12 * i + 8, segments[i].second, 4);
    }
    return policy + ibbs;
}

// A Boot Guard v2 key signature: a 2048-bit RSA key of modulus bytes C3h and exponent 10001h, and a signature
// that doesn't verify
static std::string keySignatureV2()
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

typedef std::vector<std::pair<UINT16, std::string>> HashList;
typedef std::vector<std::pair<UINT32, UINT32>> SegmentList;

// A Boot Guard v2 Boot Policy of an IBBS element with the given post-IBB digest, IBB digests (algorithm, bytes)
// and IBB segments (address, size), a PMSG element and a 2048-bit key signature that doesn't verify
static std::string bootPolicyV2(const UINT16 postIbbAlgorithm, const std::string & postIbbDigest,
                                const HashList & ibbDigests = HashList(),
                                const SegmentList & segments = SegmentList(),
                                const std::string & elements = std::string())
{
    std::string ibbs = std::string("__IBBS__") + std::string(4 + 48, '\0');
    ibbs[8] = 0x20;
    ibbs += std::string(4, '\0') + postIbbDigest + std::string(4 + 2 + 2, '\0');
    put(ibbs, 12 + 48, postIbbAlgorithm, 2);
    put(ibbs, 12 + 48 + 2, postIbbDigest.size(), 2);
    std::string digests;
    for (size_t i = 0; i < ibbDigests.size(); i++) {
        std::string digest(4, '\0');
        put(digest, 0, ibbDigests[i].first, 2);
        put(digest, 2, ibbDigests[i].second.size(), 2);
        digests += digest + ibbDigests[i].second;
    }
    put(ibbs, ibbs.size() - 4, digests.size(), 2);
    put(ibbs, ibbs.size() - 2, ibbDigests.size(), 2);
    ibbs += digests + std::string(4 + 3 + 1, '\0');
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

// A Boot Guard v2 PMDA element of version 3 that lists one region, by tag, address and size, with a SHA-256
// digest that doesn't match it
static std::string pmdaElement(const std::string & tag, const UINT32 address, const UINT32 size)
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

// A Boot Policy whose IBB lists the 16 body bytes of the data file at 48h the given number of times, with the
// right digest of them or a wrong one
static std::string ibbPolicy(const size_t listed, const bool right)
{
    std::string ibb;
    for (size_t i = 0; i < listed; i++)
        ibb += std::string(16, 'x');
    UINT8 digest[SHA256_HASH_SIZE];
    sha256(ibb.data(), (unsigned long)ibb.size(), digest);
    const std::string hash =
        right ? std::string(reinterpret_cast<const char*>(digest), SHA256_HASH_SIZE) : std::string(32, '\x5A');
    return bootPolicy(
        hash,
        std::vector<std::pair<UINT32, UINT32>>(listed, std::make_pair(topAddress(0x10000, 0x60), (UINT32)0x10)));
}

// A volume ending at 4 GB: the data file at 48h, a file for each Boot Policy from 70h, then the FIT file, with
// an entry for each policy number listed. The entries can be of another type, and of another size than the first
// policy
static UByteArray bootPolicyImage(const std::vector<std::string> & policies, const std::vector<size_t> & listed,
                                  const UINT8 type = INTEL_FIT_TYPE_BOOT_GUARD_BOOT_POLICY,
                                  const UINT32 entrySize = 0)
{
    std::vector<std::string> files;
    files.push_back(ffsFile(0x41, EFI_FV_FILETYPE_RAW, std::string(16, 'x')));
    std::vector<size_t> bodies;
    size_t offset = 0x70;
    for (size_t i = 0; i < policies.size(); i++) {
        files.push_back(ffsFile((UINT8)(0x42 + i), EFI_FV_FILETYPE_RAW, policies[i]));
        bodies.push_back(offset + 0x18);
        offset += (0x18 + policies[i].size() + 7) & ~(size_t)7;
    }
    std::vector<std::pair<UINT64, UINT8>> entries;
    for (size_t i = 0; i < listed.size(); i++)
        entries.push_back(std::make_pair((UINT64)topAddress(0x10000, bodies[listed[i]]), type));
    files.push_back(
        ffsFile(0x46, EFI_FV_FILETYPE_RAW, fitTable(entries, entrySize ? entrySize : (UINT32)policies[0].size())));
    return toBytes(topVolume(files, topAddress(0x10000, offset + 0x18)));
}

// The public modulus of a published 2048-bit test key, and its PKCS#1 v1.5 signatures with SHA-256 of the signed
// bytes of keyManifestV1, made with the exponents 17 and 65537. All are big-endian
static const char* manifestKeyModulus =
    "B9D12BAED86EB5608D750CBE5D60A22A0F3D07D04F6FD19A3AD1012F4B483860A4980637FDA4F5DCE0B14757F814819A"
    "BCA4FEEDA0D90E7C322B783553F276AB80DD3C7CD246838E2B987D76A45A6EA12D960684D8E41E2EFB36D21280473404"
    "1D28FD69A50A3DF37FB85EC360436CD4DDFC42A4A8FFF475159E23275B61E73FB8468204FCCDFEC9A4B11AF3A2FB4154"
    "116E7BB2DA8B18C4D8F161597943A60AE44C18A0BEE68E7BFC7D8E25AF8D87DADC3BEF1E35CEFF991E5907795B933ABF"
    "DD67FDC1971090265A200DAE29210CF3523FDD21AFBBC3FDFA37CF0C9D36EDD40E763A2933ED0203E21DE7E5CFA1414E"
    "CB56962A733A29EABC056B2A0367FF6B";
static const char* keyManifestSignature17 =
    "B4AC777D9A4C62658542D9297521C0793FC52CF20B25648AEC6CEF04FA641558DFA2E75AB69F34F83A2F17D46A52F075"
    "89BD81E0396F77FC3DA0DBEE7C5741F3CF4459665DD60932CBF6167F79C15B36BFD0F70517223B0E1247E0C5F23EDE14"
    "FF1AC390AC849F6479EFAE2AF8423B787DCFD255AEBEBCBD89D4077052807BC3454394195766E48CA362A5A50CF73855"
    "371765EE6FBCCD7FBE5C21989280A4B858C60FDDF6714689BA90E774D5F0D906A5C31FA1D8B190278C0E9CF4058B5740"
    "BFDF00C7F5831DEF194F27C1B4E57E989D508F552E43F503316B3C07E46BD2FAF94FA2BC188785BF922BDFF880F71B45"
    "643CFD96F4BA72D8F4FA3328C3787247";
static const char* keyManifestSignature65537 =
    "3F5BF027FC6CD441540733A0259E98A8C040CBE6C96BB84D4A52F6BB41BAB56AF9F9C409519DE4FE5F8FD993BED5048D"
    "EEF335E389781150F25224E992BDB15686CC1270AF3485C81EFB83B6FB6CFF8A5F4DA1D39B1F6E0C085E9B3BC7C3AAC6"
    "2A6C7831554C4BD997F1267920261C10545DD96E1B2568D1598CAB140339A094FDA7F68B4E3D9D8C68F476C9BB936A21"
    "EE32FD2C82CE40B81CD78DC1BECE47C93D281CCAE6E48558CE5FBA3DBF3FDC2C0586D7FCD3D596DED24622FBAC4FDA69"
    "0AA6B924C8AF5D086ED1555AF6C788B2F11E9DD50320E27DA140F53B6C0F0B1DD18DB8AB257E72E6AF5717BDD39ACB8C"
    "D5D36A305F45E864513A7C36EA13427E";

static std::string bytesOfHex(const char* hex)
{
    std::string bytes;
    for (size_t i = 0; hex[i] && hex[i + 1]; i += 2) {
        const char pair[3] = { hex[i], hex[i + 1], '\0' };
        bytes += (char)strtoul(pair, NULL, 16);
    }
    return bytes;
}

// A Boot Guard v1 Key Manifest whose key states the exponent 10001h, with the given signature
static std::string keyManifestV1(const char* signatureHex)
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

// A Boot Guard v2 Key Manifest with one hash and a 2048-bit key signature that doesn't verify
static std::string keyManifestV2()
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

TEST_CASE("A Boot Guard manifest signed with exponent 17 is valid, though its key states 10001h")
{
    const std::vector<size_t> listed(1, 0);
    std::string changed = keyManifestV1(keyManifestSignature17);
    changed[0x20] = '\x5B';
    const struct {
        std::string manifest;
        const char* check;
        bool message;
    } cases[] = {
        { keyManifestV1(keyManifestSignature17), "valid with exponent 11h, the key states 10001h\n", false },
        { keyManifestV1(keyManifestSignature65537), "valid\n", false },
        { changed, "invalid\n", true },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(bootPolicyImage(std::vector<std::string>(1, cases[i].manifest), listed,
                                             INTEL_FIT_TYPE_BOOT_GUARD_KEY_MANIFEST))
                == U_SUCCESS);
        CHECK(str(parser.getSecurityInfo()).find(std::string("Key manifest signature: ") + cases[i].check)
              != std::string::npos);
        CHECK(hasMessage(parser, "Boot Guard Key Manifest signature is invalid") == cases[i].message);
        const UModelIndex manifest = parser.getFitTable()[1].second;
        CHECK(model.type(manifest) == Types::BootGuardManifest);
        CHECK(model.fixed(manifest));
        CHECK((str(model.info(manifest)) + "\n").find(std::string("\nKey manifest signature: ") + cases[i].check)
              != std::string::npos);
        const std::vector<COVERAGE_RECORD> coverage = coverageOf(model, manifest);
        REQUIRE(coverage.size() == 1);
        CHECK(coverage[0].verdict == (cases[i].message ? CoverageVerdicts::Invalid : CoverageVerdicts::Valid));
    }
}

TEST_CASE("A FIT entry pointing at an area of FFh or 00h bytes finds it empty, not a manifest it can't parse")
{
    const std::vector<size_t> listed(1, 0);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(bootPolicyImage(std::vector<std::string>(1, std::string(0x300, '\xFF')), listed,
                                         INTEL_FIT_TYPE_BOOT_GUARD_KEY_MANIFEST))
            == U_SUCCESS);
    CHECK(hasMessage(parser, "Key Manifest area at base 88h is empty (FFh)"));
    CHECK_FALSE(hasMessage(parser, "unable to parse Key Manifest"));
    const std::vector<std::pair<std::vector<UString>, UModelIndex>> table = parser.getFitTable();
    REQUIRE(table.size() == 2);
    CHECK(table[1].first[5] == UString("Local offset: 00000018h, empty (FFh)"));

    TreeModel policyModel;
    FfsParser policyParser(&policyModel);
    REQUIRE(policyParser.parse(bootPolicyImage(std::vector<std::string>(1, std::string(0x300, '\0')), listed))
            == U_SUCCESS);
    CHECK(hasMessage(policyParser, "Boot Policy area at base 88h is empty (00h)"));
    CHECK_FALSE(hasMessage(policyParser, "unable to parse Boot Policy"));

    // Other bytes are still a manifest that can't be parsed
    TreeModel otherModel;
    FfsParser otherParser(&otherModel);
    REQUIRE(otherParser.parse(bootPolicyImage(std::vector<std::string>(1, std::string(0x300, 'x')), listed,
                                              INTEL_FIT_TYPE_BOOT_GUARD_KEY_MANIFEST))
            == U_SUCCESS);
    CHECK(hasMessage(otherParser, "unable to parse Key Manifest"));
    CHECK_FALSE(hasMessage(otherParser, "is empty"));
}

TEST_CASE("An ACM or Platform Boot Policy entry of a FIT pointing at an empty area says so too")
{
    const std::vector<size_t> listed(1, 0);
    const struct {
        UINT8 type;
        char byte;
        const char* empty;
        const char* unparsed;
    } cases[] = {
        { INTEL_FIT_TYPE_STARTUP_AC_MODULE, '\xFF', "ACM area at base 88h is empty (FFh)", "unable to parse ACM" },
        { INTEL_FIT_TYPE_PLATFORM_BOOT_POLICY, '\xFF', "Platform Boot Policy area at base 88h is empty (FFh)",
          "Platform Boot Policy doesn't fit in its item" },
        { INTEL_FIT_TYPE_STARTUP_AC_MODULE, '\x00', "ACM area at base 88h is empty (00h)", "unable to parse ACM" },
        { INTEL_FIT_TYPE_PLATFORM_BOOT_POLICY, '\x00', "Platform Boot Policy area at base 88h is empty (00h)",
          "Platform Boot Policy doesn't fit in its item" },
        { INTEL_FIT_TYPE_STARTUP_AC_MODULE, 'z', NULL, "unable to parse ACM" },
        { INTEL_FIT_TYPE_PLATFORM_BOOT_POLICY, 'z', NULL, "Platform Boot Policy doesn't fit in its item" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(bootPolicyImage(std::vector<std::string>(1, std::string(0x300, cases[i].byte)),
                                             listed, cases[i].type))
                == U_SUCCESS);
        CHECK(hasMessage(parser, cases[i].unparsed) == (cases[i].empty == NULL));
        if (cases[i].empty != NULL)
            CHECK(hasMessage(parser, cases[i].empty));
        const std::vector<std::pair<std::vector<UString>, UModelIndex>> table = parser.getFitTable();
        REQUIRE(table.size() == 2);
        CHECK((str(table[1].first[5]).find("Local offset: 00000018h, empty (") == 0) == (cases[i].empty != NULL));
    }
}

TEST_CASE("The area of a FIT entry shorter than 1000h bytes is empty whatever follows it")
{
    const std::vector<size_t> listed(1, 0);
    const std::vector<std::string> areas(1, std::string(0x200, '\xFF') + std::string(0x100, 'x'));
    const UINT8 types[] = { INTEL_FIT_TYPE_BOOT_GUARD_KEY_MANIFEST, INTEL_FIT_TYPE_BOOT_GUARD_BOOT_POLICY };
    const char* names[] = { "Key Manifest", "Boot Policy" };
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(bootPolicyImage(areas, listed, types[i], 0x200)) == U_SUCCESS);
        CHECK(hasMessage(parser, (std::string(names[i]) + " area at base 88h is empty (FFh)").c_str()));

        // An entry that covers the other bytes doesn't point at an empty area
        TreeModel longModel;
        FfsParser longParser(&longModel);
        REQUIRE(longParser.parse(bootPolicyImage(areas, listed, types[i], 0x201)) == U_SUCCESS);
        CHECK(hasMessage(longParser, (std::string("unable to parse ") + names[i]).c_str()));
    }
}

TEST_CASE("A FIT listing one Boot Policy twice is wrong, and the policy is checked once")
{
    const UByteArray image =
        bootPolicyImage(std::vector<std::string>(1, ibbPolicy(1, true)), std::vector<size_t>(2, 0));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const std::vector<COVERAGE_RECORD> coverage =
        coverageOf(model, model.index(1, 0, firstItem(model, Types::Volume)));
    CHECK(coverage.size() == 1);
    REQUIRE(!coverage.empty());
    CHECK(coverage[0].check == CoverageChecks::BootGuardIbb);
    CHECK(coverage[0].offset == 0x60);
    CHECK(coverage[0].size == 0x10);
    CHECK(coverage[0].verdict == CoverageVerdicts::Valid);
    CHECK(hasMessage(parser, "the FIT lists 2 Boot Policies where one is allowed"));
    CHECK_FALSE(hasMessage(parser, "they differ"));
    CHECK_FALSE(hasMessage(parser, "hash mismatch"));
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("Two copies of one Boot Policy the FIT lists are checked once")
{
    std::vector<size_t> listed;
    listed.push_back(0);
    listed.push_back(1);
    const UByteArray image = bootPolicyImage(std::vector<std::string>(2, ibbPolicy(1, true)), listed);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex volume = firstItem(model, Types::Volume);
    CHECK(coverageOf(model, model.index(1, 0, volume)).size() == 1);
    CHECK(coverageOf(model, model.index(2, 0, volume)).empty());
    CHECK(hasMessage(parser, "the FIT lists 2 Boot Policies where one is allowed"));
    CHECK_FALSE(hasMessage(parser, "they differ"));
    CHECK_FALSE(hasMessage(parser, "hash mismatch"));
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("Of two different Boot Policies the FIT lists, none is checked")
{
    // Which one the ACM and CSME take is theirs to decide, so neither the wrong digest nor the right one counts
    std::vector<std::string> policies;
    policies.push_back(ibbPolicy(1, false));
    policies.push_back(ibbPolicy(1, true));
    std::vector<size_t> listed;
    listed.push_back(0);
    listed.push_back(1);
    const UByteArray image = bootPolicyImage(policies, listed);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex volume = firstItem(model, Types::Volume);
    CHECK(coverageOf(model, model.index(1, 0, volume)).empty());
    CHECK(coverageOf(model, model.index(2, 0, volume)).empty());
    CHECK(hasMessage(parser,
                     "the FIT lists 2 Boot Policies where one is allowed, and they differ, so none is "
                     "checked"));
    CHECK_FALSE(hasMessage(parser, "hash mismatch"));
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("A segment a Boot Policy lists twice is one coverage record")
{
    // The ACM hashes the segment twice, so the digest covers its bytes twice over
    const UByteArray image =
        bootPolicyImage(std::vector<std::string>(1, ibbPolicy(2, true)), std::vector<size_t>(1, 0));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const std::vector<COVERAGE_RECORD> coverage =
        coverageOf(model, model.index(1, 0, firstItem(model, Types::Volume)));
    CHECK(coverage.size() == 1);
    REQUIRE(!coverage.empty());
    CHECK(coverage[0].offset == 0x60);
    CHECK(coverage[0].size == 0x10);
    CHECK(coverage[0].verdict == CoverageVerdicts::Valid);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

// A version 2 Boot Policy whose IBB is the 16 body bytes of the data file at 60h, with their right SHA-256
// digest and the given SM3 digest
static UByteArray sm3PolicyImage(const std::string & sm3Digest)
{
    const std::string ibb(16, 'x');
    UINT8 digest[SHA256_HASH_SIZE];
    sha256(ibb.data(), (unsigned long)ibb.size(), digest);
    HashList digests;
    digests.push_back(std::make_pair((UINT16)TCG_HASH_ALGORITHM_ID_SHA256,
                                     std::string(reinterpret_cast<const char*>(digest), SHA256_HASH_SIZE)));
    digests.push_back(std::make_pair((UINT16)TCG_HASH_ALGORITHM_ID_SM3, sm3Digest));
    const std::string policy = bootPolicyV2(TCG_HASH_ALGORITHM_ID_NULL, std::string(), digests,
                                            SegmentList(1, std::make_pair(topAddress(0x10000, 0x60), 0x10u)));
    return bootPolicyImage(std::vector<std::string>(1, policy), std::vector<size_t>(1, 0));
}

// The verdicts of the IBB coverage records of the Boot Policy
static std::vector<UINT8> ibbVerdicts(const TreeModel & model)
{
    const std::vector<COVERAGE_RECORD> coverage = coverageOf(model, firstItem(model, Types::BootGuardManifest));
    std::vector<UINT8> verdicts;
    for (size_t i = 0; i < coverage.size(); i++) {
        if (coverage[i].check == CoverageChecks::BootGuardIbb)
            verdicts.push_back(coverage[i].verdict);
    }
    return verdicts;
}

TEST_CASE("An SM3 IBB digest of four zero bytes is a placeholder the other digests overrule")
{
    const UINT8 zeros[4] = { };
    UINT8 placeholder[SM3_HASH_SIZE];
    sm3(zeros, sizeof(zeros), placeholder);
    const UByteArray image =
        sm3PolicyImage(std::string(reinterpret_cast<const char*>(placeholder), SM3_HASH_SIZE));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ibbVerdicts(model) == std::vector<UINT8>(1, CoverageVerdicts::Valid));
    CHECK_FALSE(hasMessage(parser, "Boot Guard IBB SM3 hash mismatch"));
    CHECK(parser.getSecurityInfo().contains("SM3: AFCC870F"));
    CHECK(parser.getSecurityInfo().contains(", a placeholder, not verified"));

    // Any other wrong SM3 digest is a mismatch
    TreeModel otherModel;
    FfsParser otherParser(&otherModel);
    REQUIRE(otherParser.parse(sm3PolicyImage(std::string(SM3_HASH_SIZE, 'Z'))) == U_SUCCESS);
    CHECK(ibbVerdicts(otherModel) == std::vector<UINT8>(1, CoverageVerdicts::Invalid));
    CHECK(hasMessage(otherParser, "Boot Guard IBB SM3 hash mismatch"));
}

TEST_CASE("A version 2 post-IBB digest of no data protects no range")
{
    UINT8 empty[SHA384_HASH_SIZE];
    const UINT8 none = 0;
    sha384(&none, 0, empty);
    const std::string noData(reinterpret_cast<const char*>(empty), SHA384_HASH_SIZE);
    const UByteArray image =
        bootPolicyImage(std::vector<std::string>(1, bootPolicyV2(TCG_HASH_ALGORITHM_ID_SHA384, noData)),
                        std::vector<size_t>(1, 0));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(parser.getSecurityInfo().contains("Post-IBB hash (SHA384): 38B060A7"));
    CHECK(parser.getSecurityInfo().contains("the hash of no data, no post-IBB range"));
    CHECK_FALSE(hasMessage(parser, "post-IBB"));
    CHECK(ParserInvariants(&model).verify(image).empty());

    // Any other digest stands for a range, which this image has no DXE volume to check
    const UByteArray other = bootPolicyImage(
        std::vector<std::string>(1, bootPolicyV2(TCG_HASH_ALGORITHM_ID_SHA384, std::string(48, 'Z'))),
        std::vector<size_t>(1, 0));
    TreeModel otherModel;
    FfsParser otherParser(&otherModel);
    REQUIRE(otherParser.parse(other) == U_SUCCESS);
    CHECK(hasMessage(otherParser, "post-IBB protected range hash can't be verified"));
}

// A volume ending at 4 GB: a data file with the body given at 60h, a Boot Guard v2 policy file whose PMDA lists
// that body under the tag given, and a FIT listing the policy, an OEM entry of type 4Eh at the body and of its
// size, and one of type 4Fh at the policy
static UByteArray pmdaRegionImage(const std::string & tag, const std::string & body)
{
    const std::string policy =
        bootPolicyV2(TCG_HASH_ALGORITHM_ID_SHA384, std::string(48, 'Z'), HashList(), SegmentList(),
                     pmdaElement(tag, topAddress(0x10000, 0x60), (UINT32)body.size()));
    std::vector<std::string> files;
    files.push_back(ffsFile(0x41, EFI_FV_FILETYPE_RAW, body));
    files.push_back(ffsFile(0x42, EFI_FV_FILETYPE_RAW, policy));
    const size_t policyOffset = 0x48 + ((0x18 + body.size() + 7) & ~(size_t)7) + 0x18;
    const size_t fitOffset = policyOffset + ((policy.size() + 7) & ~(size_t)7) + 0x18;
    const UINT8 policyType = INTEL_FIT_TYPE_BOOT_GUARD_BOOT_POLICY;
    std::vector<std::pair<UINT64, UINT8>> entries;
    entries.push_back(std::make_pair((UINT64)topAddress(0x10000, policyOffset), policyType));
    entries.push_back(std::make_pair((UINT64)topAddress(0x10000, 0x60), (UINT8)0x4E));
    entries.push_back(std::make_pair((UINT64)topAddress(0x10000, policyOffset), (UINT8)0x4F));
    std::string fit = fitTable(entries, (UINT32)policy.size());
    put(fit, 16 * 2 + 8, body.size(), 3);
    put(fit, 16 * 3 + 8, 0x10, 3);
    files.push_back(ffsFile(0x46, EFI_FV_FILETYPE_RAW, fit));
    return toBytes(topVolume(files, topAddress(0x10000, fitOffset)));
}

TEST_CASE("An OEM FIT entry is named after the PMDA region at its address and size, or by its type's range")
{
    const UByteArray image = pmdaRegionImage("_DXE", std::string(16, 'x'));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const std::vector<std::pair<std::vector<UString>, UModelIndex>> table = parser.getFitTable();
    REQUIRE(table.size() == 4);
    CHECK(table[2].first[4] == UString("PMDA region _DXE"));
    CHECK(table[2].first[5] == UString("Type: 4Eh, Local offset: 00000018h"));
    CHECK(table[3].first[4] == UString("Platform Manufacturer 4Fh"));
    CHECK(table[3].first[5] == UString("Local offset: 00000000h"));
    CHECK(ParserInvariants(&model).verify(image).empty());
}

// A PCR value extended by a SHA-256 digest
static std::string extendSha256(const std::string & pcr, const std::string & digest)
{
    const std::string both = pcr + digest;
    std::string value(SHA256_HASH_SIZE, '\0');
    sha256(both.data(), (unsigned long)both.size(), &value[0]);
    return value;
}

// A TCG_PCR_EVENT2 with one SHA-256 digest
static std::string tcgEvent(const UINT32 pcr, const UINT32 type, const std::string & digest,
                            const std::string & data)
{
    std::string event(14, '\0');
    put(event, 0, pcr, 4);
    put(event, 4, type, 4);
    put(event, 8, 1, 4);
    put(event, 12, TCG_HASH_ALGORITHM_ID_SHA256, 2);
    std::string size(4, '\0');
    put(size, 0, data.size(), 4);
    return event + digest + size + data;
}

// A FASR manifest whose events start PCR0 at locality 3 and extend it by a version and a separator, and extend
// PCR2 by a separator. It holds the PCR values they give, with PCR2's first byte changed when badPcr2 is set
static std::string fasrManifest(const bool badPcr2)
{
    const std::string separatorData(4, '\0');
    std::string separator(SHA256_HASH_SIZE, '\0');
    sha256(separatorData.data(), 4, &separator[0]);
    const std::string version(SHA256_HASH_SIZE, '\x11');
    const std::string pcr0 = extendSha256(extendSha256(std::string(31, '\0') + '\x03', version), separator);
    std::string pcr2 = extendSha256(std::string(SHA256_HASH_SIZE, '\0'), separator);
    if (badPcr2)
        pcr2[0] = (char)(pcr2[0] ^ 1);

    std::string pcrs;
    const UINT32 indexes[2] = { 0, 2 };
    const std::string values[2] = { pcr0, pcr2 };
    for (size_t i = 0; i < 2; i++) {
        std::string record(10, '\0');
        put(record, 0, indexes[i], 4);
        put(record, 4, 1, 4);
        put(record, 8, TCG_HASH_ALGORITHM_ID_SHA256, 2);
        pcrs += record + values[i];
    }
    const std::string events = tcgEvent(0, TCG_EV_NO_ACTION, std::string(SHA256_HASH_SIZE, '\0'),
                                        std::string("StartupLocality\0\x03", 17))
        + tcgEvent(0, TCG_EV_S_CRTM_VERSION, version, std::string("v1\0", 3))
        + tcgEvent(0, TCG_EV_SEPARATOR, separator, separatorData)
        + tcgEvent(2, TCG_EV_SEPARATOR, separator, separatorData);

    std::string header(sizeof(FASR_MANIFEST_HEADER), '\0');
    header.replace(0, 8, "_FSRCRT_");
    put(header, 8, 0x100, 4);
    put(header, 0x0C, 2024, 2);
    header[0x0E] = 8;
    header[0x0F] = 16;
    header[0x11] = 37;
    header[0x12] = 32;
    put(header, 0x1C, header.size() + pcrs.size() + events.size(), 4);
    put(header, 0x20, 2, 4);
    put(header, 0x24, header.size(), 4);
    put(header, 0x28, 4, 4);
    put(header, 0x2C, header.size() + pcrs.size(), 4);
    std::string signatureSize(4, '\0');
    put(signatureSize, 0, 8, 4);
    return header + pcrs + events + signatureSize + std::string(8, '\x30');
}

TEST_CASE("An OEM FIT entry at FASR manifests is named after them, and their PCR values are checked")
{
    std::vector<std::string> files;
    files.push_back(ffsFile(0x47, EFI_FV_FILETYPE_RAW, fasrManifest(false) + fasrManifest(true)));
    const size_t fitOffset = 0x48 + ((files[0].size() + 7) & ~(size_t)7) + 0x18;
    const std::vector<std::pair<UINT64, UINT8>> entries(1, std::make_pair(topAddress(0x10000, 0x60), (UINT8)0x49));
    files.push_back(ffsFile(0x46, EFI_FV_FILETYPE_RAW, fitTable(entries)));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(topVolume(files, topAddress(0x10000, fitOffset)))) == U_SUCCESS);
    const std::vector<std::pair<std::vector<UString>, UModelIndex>> table = parser.getFitTable();
    REQUIRE(table.size() == 2);
    CHECK(str(table[1].first[4]) == "FASR manifest");
    CHECK(str(table[1].first[5]) == "Type: 49h, Local offset: 00000018h, Manifests: 2");

    const std::string info = str(parser.getSecurityInfo());
    CHECK(info.find("Version: 100h\nBuild time: 2024-08-16 00:37:32\n") != std::string::npos);
    CHECK(info.find("Event 0: PCR0, EV_NO_ACTION, SHA256: " + std::string(64, '0') + ", StartupLocality 3\n")
          != std::string::npos);
    CHECK(info.find("Event 1: PCR0, EV_S_CRTM_VERSION, SHA256: " + std::string(64, '1') + ", v1\n")
          != std::string::npos);
    CHECK(info.find("Signature size: 8h\n") != std::string::npos);
    size_t matches = 0;
    for (size_t at = info.find(", matches its events"); at != std::string::npos;
         at = info.find(", matches its events", at + 1))
        matches++;
    CHECK(matches == 3);
    CHECK(hasMessage(parser, "PCR2 of the FASR manifest at"));
    CHECK_FALSE(hasMessage(parser, "PCR0 of the FASR manifest at"));
}

TEST_CASE("A FIT in a raw area is a table with an item for each entry")
{
    const std::string update = microcodeUpdate(0x3D0, 0x400);
    std::vector<std::string> files;
    files.push_back(ffsFile(0x47, EFI_FV_FILETYPE_RAW, update));
    const size_t fitOffset = 0x48 + ((files[0].size() + 7) & ~(size_t)7) + 0x18 + 0x10;
    std::vector<std::pair<UINT64, UINT8>> entries;
    entries.push_back(std::make_pair((UINT64)topAddress(0x10000, 0x60), (UINT8)INTEL_FIT_TYPE_MICROCODE));
    entries.push_back(std::make_pair((UINT64)0, (UINT8)INTEL_FIT_TYPE_EMPTY));
    // The pointer leads to the first table, nothing to the second
    const std::string table = fitTable(entries);
    files.push_back(
        ffsFile(0x46, EFI_FV_FILETYPE_RAW, std::string(0x10, '\x5A') + table + std::string(8, '\x3C')));
    files.push_back(ffsFile(0x45, EFI_FV_FILETYPE_RAW, table + std::string(8, '\x3C')));
    const UByteArray image = toBytes(topVolume(files, topAddress(0x10000, fitOffset)));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);

    const UModelIndex volume = firstItem(model, Types::Volume);
    const UModelIndex fitFile = model.index(1, 0, volume);
    REQUIRE(model.rowCount(fitFile) == 3);
    const UModelIndex tableItem = model.index(1, 0, fitFile);
    CHECK(model.type(tableItem) == Types::DirectoryTable);
    CHECK(model.subtype(tableItem) == Subtypes::FitTable);
    CHECK(model.name(tableItem) == UString("FIT"));
    CHECK(model.text(tableItem).isEmpty());
    CHECK(model.header(tableItem).size() == 0x10);
    CHECK(str(model.info(tableItem)).find("Entry count: 2\n") != std::string::npos);
    CHECK(model.fixed(tableItem));
    REQUIRE(model.rowCount(tableItem) == 2);
    const UModelIndex entryItem = model.index(0, 0, tableItem);
    CHECK(model.type(entryItem) == Types::DirectoryTableEntry);
    CHECK(model.name(entryItem) == UString("Microcode"));
    CHECK(str(model.info(entryItem)).find(str(usprintf("Address: %016" PRIX64 "h", entries[0].first)))
          != std::string::npos);

    // The FIT tab still reads the table, its entry leads to the update and the reference starts at the entry
    const std::vector<std::pair<std::vector<UString>, UModelIndex>> rows = parser.getFitTable();
    REQUIRE(rows.size() == 3);
    CHECK(rows[0].second == tableItem);
    CHECK(model.type(rows[1].second) == Types::IntelMicrocode);
    // The entry's item says all the tab says: the size of the update, which the entry leaves out, and its info
    REQUIRE_FALSE(rows[1].first[5].isEmpty());
    const std::string entryInfo = str(model.info(entryItem));
    CHECK(entryInfo.find("\nSize: 1h (1)\n") != std::string::npos);
    CHECK(entryInfo.find("\nComponent size: 400h (1024)\n") != std::string::npos);
    CHECK(entryInfo.find("\nInformation: " + str(rows[1].first[5])) != std::string::npos);
    // An entry the tab says nothing about gets nothing added
    CHECK(str(model.info(model.index(1, 0, tableItem))).find("Information: ") == std::string::npos);
    const std::vector<REFERENCE_RECORD> references = referencesOf(model, entryItem);
    REQUIRE(references.size() == 1);
    CHECK(references[0].field == 0);

    // The table nothing points to is shown the same way and doesn't fix its file
    const UModelIndex otherFile = model.index(2, 0, volume);
    REQUIRE(model.rowCount(otherFile) == 2);
    CHECK(model.subtype(model.index(0, 0, otherFile)) == Subtypes::FitTable);
    CHECK_FALSE(model.fixed(otherFile));
    CHECK(ParserInvariants(&model).verify(image).empty());
}

static std::string startupApData()
{
    return std::string(RECOVERY_STARTUP_AP_DATA_X86_128K.constData(), RECOVERY_STARTUP_AP_DATA_X86_SIZE);
}

TEST_CASE("Startup AP data in a padding file is an item of its own, with the data behind it next to it")
{
    const std::string manifest = keyManifestV2();
    for (int i = 0; i < 2; i++) {
        CAPTURE(i);
        const bool withManifest = i != 0;
        const std::string behind = std::string(0x30, '\xFF') + (withManifest ? manifest : std::string());
        const std::vector<std::string> files(
            1, ffsFile(0xFF, EFI_FV_FILETYPE_PAD, std::string(0x20, '\xFF') + startupApData() + behind));
        const UByteArray image = toBytes(topVolume(files));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex data = firstItem(model, Types::StartupApDataEntry);
        REQUIRE(data.isValid());
        CHECK(model.name(data) == UString("Startup AP data"));
        CHECK(model.rowCount(data) == 0);
        CHECK(model.bodySize(data) == RECOVERY_STARTUP_AP_DATA_X86_SIZE);
        CHECK(str(model.info(data)).find("Jump target: F000:FFD0") != std::string::npos);
        CHECK(model.fixed(data));
        const UModelIndex file = data.parent();
        CHECK(model.name(file) == UString("Startup AP data padding file"));
        REQUIRE(model.rowCount(file) == 3 + withManifest);
        CHECK(model.type(model.index(0, 0, file)) == Types::FreeSpace);
        CHECK(model.index(1, 0, file) == data);
        CHECK(model.subtype(model.index(2, 0, file)) == Subtypes::OnePadding);
        if (withManifest) {
            // Nothing finds a padding file by its GUID, so what it holds stays at its address
            CHECK(model.type(model.index(3, 0, file)) == Types::BootGuardManifest);
            CHECK(model.fixed(model.index(3, 0, file)));
        }
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("The address of the reset vector in a padding file has a name, if nothing else stands behind it")
{
    const std::string address("\xF0\xFF\xFF\xFF\0\0\0\0", 8);
    for (int i = 0; i < 3; i++) {
        CAPTURE(i);
        const std::string bodies[] = { address + std::string(0x50, '\xFF'),
                                       address + std::string(0x4F, '\xFF') + "x",
                                       "\xE0" + address.substr(1) + std::string(0x50, '\xFF') };
        const UByteArray image =
            toBytes(ffsVolume(std::vector<std::string>(1, ffsFile(0xFF, EFI_FV_FILETYPE_PAD, bodies[i]))));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK(hasMessage(parser, "non-UEFI data found in padding file") == (i > 0));
        const UModelIndex file = firstItem(model, Types::File);
        REQUIRE(file.isValid());
        CHECK(model.name(file)
              == UString(i == 0 ? "Reset vector address padding file" : "Non-empty padding file"));
        if (i > 0)
            continue;
        REQUIRE(model.rowCount(file) == 2);
        const UModelIndex data = model.index(0, 0, file);
        CHECK(model.type(data) == Types::Padding);
        CHECK(model.name(data) == UString("Reset vector address"));
        CHECK(model.body(data) == toBytes(address));
        CHECK(str(model.info(data)).find("Address: FFFFFFF0h") != std::string::npos);
        CHECK(model.type(model.index(1, 0, file)) == Types::FreeSpace);
    }
}

TEST_CASE("Startup code for a swap of the top 64 KB blocks has a name")
{
    // It stands 64 KB and 80h bytes before the end of the volume and has the jump of the reset vector at 70h
    std::string code(0x80, '\x90');
    code.replace(0, 15, std::string("\x66\x2E\x0F\x01\x16\xE1\xFF\x0F\x20\xC0\x0C\x01\x0F\x22\xC0", 15));
    code[0x70] = '\xE9';
    std::string noJump = code;
    noJump[0x70] = '\x90';
    std::string noSwitch = code;
    noSwitch[7] = '\x90';
    const struct {
        std::string code;
        UINT32 distance; // From the start of the code to the end of the volume
        bool known;
    } cases[] = {
        { code, 0x10080, true }, { code, 0x10070, false }, { noJump, 0x10080, false }, { noSwitch, 0x10080, false }
    };
    const UINT32 volumeSize = 0x20000;
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const std::string before(volumeSize - cases[i].distance - 0x48 - 0x18, '\xFF');
        const UByteArray image = toBytes(ffsVolume(
            std::vector<std::string>(
                1, ffsFile(0xFF, EFI_FV_FILETYPE_PAD, before + cases[i].code + std::string(0x100, '\xFF'))),
            volumeSize));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK(hasMessage(parser, "non-UEFI data found in padding file") == !cases[i].known);
        const UModelIndex file = firstItem(model, Types::File);
        REQUIRE(file.isValid());
        CHECK(model.name(file)
              == UString(cases[i].known ? "Top swap startup code padding file" : "Non-empty padding file"));
        if (!cases[i].known)
            continue;
        REQUIRE(model.rowCount(file) == 3);
        const UModelIndex data = model.index(1, 0, file);
        CHECK(model.type(data) == Types::Padding);
        CHECK(model.name(data) == UString("Top swap startup code"));
        CHECK(model.body(data) == toBytes(code));
        CHECK(str(model.info(data)).find("Top swap block size: 10000h (65536)") != std::string::npos);
        CHECK(model.type(model.index(2, 0, file)) == Types::FreeSpace);
    }
}

TEST_CASE("Startup AP data is found behind other data too, but not in the header of a volume")
{
    // The vector can also stand in the first 16 bytes of a volume, which its header keeps for it. The vector's
    // words add up to zero, so the header's checksum stays right
    std::string volume = ffsVolume(
        std::vector<std::string>(1,
                                 ffsFile(0xFF, EFI_FV_FILETYPE_PAD,
                                         std::string(0x11, '\x3C') + startupApData() + std::string(8, '\xFF'))),
        0x1000);
    volume.replace(0, RECOVERY_STARTUP_AP_DATA_X86_SIZE, startupApData());
    const UByteArray image = toBytes(std::string(0x1000, '\xFF') + volume);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(countItems(model, Types::Volume) == 1);
    REQUIRE(countItems(model, Types::StartupApDataEntry) == 1);
    const UModelIndex data = firstItem(model, Types::StartupApDataEntry);
    CHECK(model.type(data.parent()) == Types::Padding);
    CHECK(model.offset(data) == 0x11);
    CHECK(model.name(data.parent().parent()) == UString("Non-empty padding file"));
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("A FIT outside of files and one in a padding file are fixed at their places")
{
    const std::vector<std::pair<UINT64, UINT8>> entries(1, std::make_pair((UINT64)0, (UINT8)INTEL_FIT_TYPE_EMPTY));
    const std::string table = fitTable(entries);
    const std::vector<std::string> files(1, ffsFile(0x22, EFI_FV_FILETYPE_PAD, table + std::string(8, '\x3C')));
    const UByteArray image =
        toBytes(table + std::string(0x1000 - table.size(), '\xFF') + ffsVolume(files, 0x1000));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(countItems(model, Types::DirectoryTable) == 2);
    const UModelIndex second = firstItem(model, Types::DirectoryTable, firstItem(model, Types::Volume));
    const UModelIndex tables[] = { firstItem(model, Types::DirectoryTable), second };
    for (int i = 0; i < 2; i++) {
        CAPTURE(i);
        REQUIRE(tables[i].isValid());
        CHECK(model.base(tables[i]) == (i == 0 ? 0 : 0x1000 + 0x48 + 0x18));
        CHECK(model.fixed(tables[i]));
        CHECK(model.fixed(model.index(0, 0, tables[i])));
    }
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("The FIT signature alone makes no table")
{
    std::vector<std::pair<UINT64, UINT8>> entries(2, std::make_pair((UINT64)0, (UINT8)INTEL_FIT_TYPE_EMPTY));
    const std::string table = fitTable(entries);
    std::string version = table, type = table, size = table, header = table, count = table;
    put(version, 12, 0x4C3B, 2);
    version.append(16, '\0');
    type[14] = 0x0D;
    put(size, 8, 5, 3);
    header[0x1E] = 0;
    put(count, 8, 1, 3);
    // More entries than any real table has would only fill the tree
    const std::string large = fitTable(std::vector<std::pair<UINT64, UINT8>>(256, entries[0]));
    const std::string broken[] = { version, type, size, header, count, large };
    for (size_t i = 0; i < sizeof(broken) / sizeof(broken[0]); i++) {
        CAPTURE(i);
        const std::vector<std::string> files(1, ffsFile(0x46, EFI_FV_FILETYPE_RAW, broken[i]));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(ffsVolume(files, 0x2000))) == U_SUCCESS);
        CHECK(countItems(model, Types::DirectoryTable) == 0);
    }
}

TEST_CASE("An OEM FIT entry at a whole microcode update is read as one, and one with a bad checksum isn't")
{
    // The good update's file body is at 60h, the broken one's at 478h, and the FIT's at 890h
    const std::string update = microcodeUpdate(0x3D0, 0x400);
    std::string broken = update;
    broken[0x100] ^= 1;
    std::vector<std::string> files;
    files.push_back(ffsFile(0x41, EFI_FV_FILETYPE_RAW, update));
    files.push_back(ffsFile(0x42, EFI_FV_FILETYPE_RAW, broken));
    std::vector<std::pair<UINT64, UINT8>> entries;
    entries.push_back(std::make_pair((UINT64)topAddress(0x10000, 0x60), (UINT8)0x70));
    entries.push_back(std::make_pair((UINT64)topAddress(0x10000, 0x478), (UINT8)0x70));
    files.push_back(ffsFile(0x46, EFI_FV_FILETYPE_RAW, fitTable(entries, 0)));
    const UByteArray image = toBytes(topVolume(files, topAddress(0x10000, 0x890)));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const std::vector<std::pair<std::vector<UString>, UModelIndex>> table = parser.getFitTable();
    REQUIRE(table.size() == 3);
    CHECK(table[1].first[1] == UString("00000400h"));
    CHECK(table[1].first[4] == UString("Microcode"));
    CHECK(table[1].first[5]
          == UString("Type: 70h, CPU signature: 000906A3h, Revision: 00000000h, Date: 15.06.2020"));
    CHECK(table[2].first[1] == UString("00000000h"));
    CHECK(table[2].first[4] == UString("Platform Manufacturer 70h"));
    CHECK(table[2].first[5] == UString("Local offset: 00000000h"));
    CHECK(ParserInvariants(&model).verify(image).empty());
}

// A volume ending at 4 GB with a Platform Boot Policy holding the key hash given, a Boot Guard v2 Key Manifest
// signed with keySignatureV2's key, and a FIT listing both
static UByteArray platformBootPolicyImage(const std::string & keyHash)
{
    std::string policy(4 + 16, '\0');
    std::string element = std::string("BTGC")
        + std::string(4, '\0')
        + std::string("\x01\x00\x01\xD9\x4F\xC0\x0B\x00\x00\x80\x44\x00", 12)
        + keyHash;
    put(element, 4, element.size() - 8, 4);
    policy += element;
    put(policy, 0, policy.size(), 4);
    std::string manifest = std::string("__KEYM__") + std::string(16, '\0');
    manifest[8] = 0x21;
    put(manifest, 12, manifest.size(), 2);
    manifest[17] = 0x10;
    put(manifest, 20, TCG_HASH_ALGORITHM_ID_SHA384, 2);
    manifest += keySignatureV2();

    // The policy file's body is at 60h, the manifest file's follows it, then the FIT file's
    std::vector<std::string> files;
    files.push_back(ffsFile(0x41, EFI_FV_FILETYPE_RAW, policy));
    files.push_back(ffsFile(0x42, EFI_FV_FILETYPE_RAW, manifest));
    const size_t manifestOffset = 0x48 + ((0x18 + policy.size() + 7) & ~(size_t)7) + 0x18;
    const size_t fitOffset = manifestOffset + ((manifest.size() + 7) & ~(size_t)7) + 0x18;
    std::vector<std::pair<UINT64, UINT8>> entries;
    entries.push_back(
        std::make_pair((UINT64)topAddress(0x10000, 0x60), (UINT8)INTEL_FIT_TYPE_PLATFORM_BOOT_POLICY));
    const UINT8 manifestType = INTEL_FIT_TYPE_BOOT_GUARD_KEY_MANIFEST;
    entries.push_back(std::make_pair((UINT64)topAddress(0x10000, manifestOffset), manifestType));
    files.push_back(ffsFile(0x46, EFI_FV_FILETYPE_RAW, fitTable(entries, 0)));
    return toBytes(topVolume(files, topAddress(0x10000, fitOffset)));
}

TEST_CASE("A Platform Boot Policy's key hash is checked against the Key Manifest's public key")
{
    const std::string key = std::string(256, '\xC3') + std::string("\x01\x00\x01\x00", 4);
    UINT8 digest[SHA384_HASH_SIZE];
    sha384(key.data(), (unsigned long)key.size(), digest);
    const std::string keyHash(reinterpret_cast<const char*>(digest), SHA384_HASH_SIZE);

    const UByteArray image = platformBootPolicyImage(keyHash);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const std::vector<std::pair<std::vector<UString>, UModelIndex>> table = parser.getFitTable();
    REQUIRE(table.size() == 3);
    CHECK(table[1].first[5]
          == UString("Local offset: 00000000h, Total size: 58h, key hash matches the Key Manifest's key"));
    CHECK(parser.getSecurityInfo().contains("Element: BTGC, data size 3Ch\nUnknown: 010001D94FC00B0000804400\n"));
    CHECK_FALSE(hasMessage(parser, "Platform Boot Policy"));
    CHECK(ParserInvariants(&model).verify(image).empty());

    const UByteArray other = platformBootPolicyImage(std::string(SHA384_HASH_SIZE, 'Z'));
    TreeModel otherModel;
    FfsParser otherParser(&otherModel);
    REQUIRE(otherParser.parse(other) == U_SUCCESS);
    const std::vector<std::pair<std::vector<UString>, UModelIndex>> otherTable = otherParser.getFitTable();
    REQUIRE(otherTable.size() == 3);
    CHECK(otherTable[1].first[5]
          == UString("Local offset: 00000000h, Total size: 58h, key hash differs from the Key Manifest's key"));
    CHECK(hasMessage(otherParser, "Platform Boot Policy key hash differs"));
}

// A volume ending at 4 GB with a Key Manifest, a Boot Policy and a FIT that lists both
static UByteArray bootGuardChainImage(const std::string & keyManifest, const std::string & policy)
{
    std::vector<std::string> files;
    files.push_back(ffsFile(0x41, EFI_FV_FILETYPE_RAW, keyManifest));
    files.push_back(ffsFile(0x42, EFI_FV_FILETYPE_RAW, policy));
    const size_t policyOffset = 0x48 + ((0x18 + keyManifest.size() + 7) & ~(size_t)7) + 0x18;
    const size_t fitOffset = policyOffset + ((policy.size() + 7) & ~(size_t)7) + 0x18;
    const UINT8 types[] = { INTEL_FIT_TYPE_BOOT_GUARD_KEY_MANIFEST, INTEL_FIT_TYPE_BOOT_GUARD_BOOT_POLICY };
    std::vector<std::pair<UINT64, UINT8>> entries;
    entries.push_back(std::make_pair((UINT64)topAddress(0x10000, 0x60), types[0]));
    entries.push_back(std::make_pair((UINT64)topAddress(0x10000, policyOffset), types[1]));
    files.push_back(ffsFile(0x46, EFI_FV_FILETYPE_RAW, fitTable(entries, 0)));
    return toBytes(topVolume(files, topAddress(0x10000, fitOffset)));
}

TEST_CASE("The hash in the Key Manifest is checked against the key the Boot Policy is signed with")
{
    // The hash covers the modulus of keySignatureV2's key alone
    const std::string modulus(256, '\xC3');
    UINT8 digest[SHA256_HASH_SIZE];
    sha256(modulus.data(), (unsigned long)modulus.size(), digest);
    const std::string hash(reinterpret_cast<const char*>(digest), SHA256_HASH_SIZE);

    const std::string policyV1 =
        bootPolicy(std::string(32, '\x5A'), SegmentList()) + std::string("__PMSG__\x10") + keySignatureV2();
    const std::string policyV2 = bootPolicyV2(TCG_HASH_ALGORITHM_ID_SHA256, std::string(32, '\x5A'));
    const std::string otherV1 = keyManifestV1(keyManifestSignature65537);
    const std::string otherV2 = keyManifestV2();
    std::string rightV1 = otherV1, rightV2 = otherV2;
    rightV1.replace(16, hash.size(), hash);
    rightV2.replace(36, hash.size(), hash);
    // A hash algorithm the check doesn't know, and a hash for something else than the Boot Policy
    std::string unknown = rightV2, unrelated = rightV2;
    put(unknown, 32, TCG_HASH_ALGORITHM_ID_SHA512, 2);
    put(unrelated, 24, 0x10, 8);

    const struct {
        std::string keyManifest;
        std::string policy;
        const char* check;
        bool message;
    } cases[] = {
        { rightV1, policyV1, "valid\n", false },
        { otherV1, policyV1, "invalid\n", true },
        { rightV2, policyV2, "valid\n", false },
        { otherV2, policyV2, "invalid\n", true },
        { unknown, policyV2, "not verified, SHA512 isn't supported\n", false },
        { unrelated, policyV2, "not verified, the manifest has no hash\n", false },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = bootGuardChainImage(cases[i].keyManifest, cases[i].policy);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const std::vector<std::pair<std::vector<UString>, UModelIndex>> table = parser.getFitTable();
        REQUIRE(table.size() == 3);
        const std::string line = std::string("\nBoot policy key hash: ") + cases[i].check;
        CHECK(str(parser.getSecurityInfo()).find(line) != std::string::npos);
        // Both ends of the link say whether it holds
        for (size_t j = 1; j < table.size(); j++) {
            CAPTURE(j);
            CHECK(model.type(table[j].second) == Types::BootGuardManifest);
            CHECK((str(model.info(table[j].second)) + "\n").find(line) != std::string::npos);
        }
        CHECK(hasMessage(parser, "Boot Policy key hash stored in Key Manifest differs") == cases[i].message);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("The OEM FIT entry of a _FBM region shows the ranges its table lists, if the region holds them")
{
    std::string fbm(8 + 2 * 16, '\0');
    put(fbm, 0, 2, 8);
    put(fbm, 8, 0xFF000000, 8);
    put(fbm, 16, 0x3C000, 8);
    put(fbm, 24, 0xFF040000, 8);
    put(fbm, 32, 0x40000, 8);
    const UByteArray image = pmdaRegionImage("_FBM", fbm);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const std::vector<std::pair<std::vector<UString>, UModelIndex>> table = parser.getFitTable();
    REQUIRE(table.size() == 4);
    CHECK(table[2].first[4] == UString("PMDA region _FBM"));
    CHECK(table[2].first[5]
          == UString("Type: 4Eh, Local offset: 00000018h, Ranges: FF000000h+3C000h, FF040000h+40000h"));
    CHECK(ParserInvariants(&model).verify(image).empty());

    // A count of three pairs in a region of two
    std::string tooMany = fbm;
    put(tooMany, 0, 3, 8);
    TreeModel tooManyModel;
    FfsParser tooManyParser(&tooManyModel);
    REQUIRE(tooManyParser.parse(pmdaRegionImage("_FBM", tooMany)) == U_SUCCESS);
    const std::vector<std::pair<std::vector<UString>, UModelIndex>> tooManyTable = tooManyParser.getFitTable();
    REQUIRE(tooManyTable.size() == 4);
    CHECK(tooManyTable[2].first[5]
          == UString("Type: 4Eh, Local offset: 00000018h, Ranges: 3, more than the region holds"));
}

// A version 3.0 ACM header of E1h dwords, which a 3072-bit key fills, of the module size given in dwords, and
// zeros after it up to the length given
static const UINT32 ACM_V3_HEADER_DWORDS = 0xE1;
static std::string acmV3(const UINT32 moduleDwords, const size_t length)
{
    std::string acm(length, '\0');
    put(acm, 0, 2, 2);
    put(acm, 2, 1, 2);
    put(acm, 4, ACM_V3_HEADER_DWORDS, 4);
    put(acm, 8, 0x30000, 4);
    put(acm, 0x10, 0x8086, 4);
    put(acm, INTEL_ACM_MODULE_SIZE_OFFSET, moduleDwords, 4);
    put(acm, 0x78, 0x60, 4);
    return acm;
}

// A volume ending at 4 GB: a raw file with the bytes given at 60h, and a FIT listing a startup ACM there
static UByteArray startupAcmImage(const std::string & acm)
{
    std::vector<std::string> files;
    files.push_back(ffsFile(0x47, EFI_FV_FILETYPE_RAW, acm));
    const size_t fitOffset = 0x48 + ((0x18 + acm.size() + 7) & ~(size_t)7) + 0x18;
    const std::vector<std::pair<UINT64, UINT8>> entries(
        1, std::make_pair(topAddress(0x10000, 0x60), (UINT8)INTEL_FIT_TYPE_STARTUP_AC_MODULE));
    files.push_back(ffsFile(0x46, EFI_FV_FILETYPE_RAW, fitTable(entries)));
    return toBytes(topVolume(files, topAddress(0x10000, fitOffset)));
}

// A raw file that holds 8 bytes of other data, the component, and 8 bytes more, in a volume without a FIT
static UByteArray componentImage(const std::string & component)
{
    const std::string data(8, '\x3C');
    return toBytes(
        topVolume(std::vector<std::string>(1, ffsFile(0x47, EFI_FV_FILETYPE_RAW, data + component + data))));
}

TEST_CASE("Boot Guard manifests and ACMs in a raw area are items, whether or not a FIT lists them")
{
    const UINT32 moduleDwords = ACM_V3_HEADER_DWORDS + 0x40;
    const struct {
        std::string component;
        UINT8 type;
        UINT8 subtype;
        UINT32 headerSize;
        const char* name;
        const char* info;
    } cases[] = {
        { keyManifestV1(keyManifestSignature65537), Types::BootGuardManifest, Subtypes::KeyManifest, 0x10,
          "Boot Guard key manifest", "\nVersion: 10h\nKM version: 01h\nKM SVN: 00h\nKM ID: 01h\n" },
        { keyManifestV2(), Types::BootGuardManifest, Subtypes::KeyManifest, 0x18, "Boot Guard key manifest",
          "\nVersion: 21h\nKM version: 01h\nKM SVN: 03h\nKM ID: 01h\n" },
        { bootPolicyV2(TCG_HASH_ALGORITHM_ID_SHA256, std::string(32, '\x5A')), Types::BootGuardManifest,
          Subtypes::BootPolicy, 0x14, "Boot Guard boot policy",
          "\nVersion: 23h\nBPM revision: 00h\nBP SVN: 00h\nACM SVN: 00h\nNEM data size: 0000h\n" },
        { acmV3(moduleDwords, 4 * moduleDwords), Types::IntelAcm, Subtypes::StartupAcm, 4 * ACM_V3_HEADER_DWORDS,
          "Startup ACM", "\nHeader version: 00030000h\n" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = componentImage(cases[i].component);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        REQUIRE(countItems(model, cases[i].type) == 1);
        const UModelIndex item = firstItem(model, cases[i].type);
        CHECK(model.subtype(item) == cases[i].subtype);
        CHECK(model.base(item) == 0x68);
        CHECK(model.headerSize(item) == cases[i].headerSize);
        CHECK(model.fullSize(item) == cases[i].component.size());
        CHECK(str(model.name(item)) == cases[i].name);
        // Keys, signatures and lists are for the Security tab
        CHECK((str(model.info(item)) + "\n").find(cases[i].info) != std::string::npos);
        CHECK(str(model.info(item)).find("public key") == std::string::npos);
        CHECK_FALSE(model.fixed(item));
        CHECK_FALSE(model.fixed(item.parent()));
        // Nothing vouches for a component no FIT lists, so it is no part of what the Security tab tells
        CHECK(parser.getSecurityInfo().isEmpty());
        CHECK(parser.getPublicKeys().empty());
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("The elements of a Boot Guard boot policy are items in it")
{
    const SegmentList segments(2, std::make_pair(0xFFFF0000U, 0x10U));
    const std::string signature = keySignatureV2();
    // A version 1.0 manifest has the version of its key signature element in front of the key signature
    const std::string policyV1 =
        bootPolicy(std::string(32, '\x5A'), segments) + std::string("__PMSG__\x10", 9) + signature;
    const std::string txt = std::string("__TXTS__\x22\0\x10\0\0\0\0\0", 16);
    const std::string other = std::string("__WXYZ__\x30\0\x0E\0\x01\x02", 14);
    const std::string policyV2 = bootPolicyV2(TCG_HASH_ALGORITHM_ID_SHA256, std::string(32, '\x5A'), HashList(),
                                              segments, txt + other + pmdaElement("TAG1", 0xFFFF0000, 0x10));
    std::string broken = policyV2;
    const size_t place = broken.find("__TXTS__");
    REQUIRE(place != std::string::npos);
    broken[place + 10] = 0x0F; // Its size doesn't lead to the next element

    struct Element {
        const char* name;
        const char* info;
    };
    const Element elementsV1[] = {
        { "IBB element", "Structure ID: __IBBS__\nVersion: 01h\nFlags: 00000000h\nIBB segment count: 2\n" },
        { "Key signature",
          "Structure ID: __PMSG__\nVersion: 10h\nKey algorithm: RSA\nKey size: 2048 bits\n"
          "Signature scheme: 0014h\nHash algorithm: SHA256\n" },
    };
    const Element elementsV2[] = {
        { "IBB element", "Structure ID: __IBBS__\nVersion: 20h\nSet number: 00h\nFlags: 00000000h\n" },
        { "TXT element", "Structure ID: __TXTS__\nVersion: 22h\n" },
        { "Unknown element", "Structure ID: __WXYZ__\nVersion: 30h\n" },
        { "Platform manufacturer data element", "Structure ID: __PMDA__\nVersion: 20h\n" },
        { "Key signature",
          "Structure ID: __PMSG__\nVersion: 20h\nKey algorithm: RSA\nKey size: 2048 bits\n"
          "Signature scheme: 0014h\nHash algorithm: SHA256\n" },
    };
    const struct {
        std::string policy;
        const Element* elements;
        int count;
    } cases[] = { { policyV1, elementsV1, 2 }, { policyV2, elementsV2, 5 }, { broken, NULL, 0 } };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = componentImage(cases[i].policy);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        REQUIRE(countItems(model, Types::BootGuardManifest) == 1);
        const UModelIndex policy = firstItem(model, Types::BootGuardManifest);
        CHECK(model.fullSize(policy) == cases[i].policy.size());
        REQUIRE(model.rowCount(policy) == cases[i].count);
        for (int j = 0; j < cases[i].count; j++) {
            CAPTURE(j);
            const UModelIndex element = model.index(j, 0, policy);
            CHECK(model.type(element) == Types::BootPolicyElement);
            CHECK(str(model.name(element)) == cases[i].elements[j].name);
            CHECK(model.text(element).isEmpty());
            CHECK((str(model.info(element)) + "\n").find(cases[i].elements[j].info) != std::string::npos);
        }
    }
}

TEST_CASE("The signature of a Boot Guard manifest or the start of an ACM alone makes no item")
{
    std::vector<std::string> near;
    // A key version, a signature size other than the key's, a key algorithm that isn't known
    const size_t keys[] = { 0x30, keyManifestV2().size() - keySignatureV2().size() };
    const std::string manifests[] = { keyManifestV1(keyManifestSignature65537), keyManifestV2() };
    for (size_t i = 0; i < 2; i++) {
        std::string changed = manifests[i];
        changed[keys[i] + 3] = 0x20;
        near.push_back(changed);
        changed = manifests[i];
        put(changed, keys[i] + 10 + 256 + 3, 3072, 2);
        near.push_back(changed);
        changed = manifests[i];
        put(changed, keys[i] + 1, 2, 2);
        near.push_back(changed);
        near.push_back(manifests[i].substr(0, manifests[i].size() - 0x20));
    }
    std::string policy = bootPolicyV2(TCG_HASH_ALGORITHM_ID_SHA256, std::string(32, '\x5A'));
    put(policy, 10, 0x15, 2);
    near.push_back(policy);
    near.push_back(std::string("__ACBP__") + std::string(0x40, '\x10'));
    // An unknown header version, another vendor, a header too small for its key, and a module past the area
    const UINT32 moduleDwords = ACM_V3_HEADER_DWORDS + 0x40;
    const std::string acm = acmV3(moduleDwords, 4 * moduleDwords);
    const struct {
        size_t offset;
        UINT32 value;
    } fields[] = { { 8, 0x20000 }, { 0x10, 0x8087 }, { 4, 0x20 }, { INTEL_ACM_MODULE_SIZE_OFFSET, 0x40000000 } };
    for (size_t i = 0; i < sizeof(fields) / sizeof(fields[0]); i++) {
        near.push_back(acm);
        put(near.back(), fields[i].offset, fields[i].value, 4);
    }
    for (size_t i = 0; i < near.size(); i++) {
        CAPTURE(i);
        const UByteArray image = componentImage(near[i]);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(countItems(model, Types::BootGuardManifest) == 0);
        CHECK(countItems(model, Types::IntelAcm) == 0);
        CHECK_FALSE(hasMessage(parser, "Manifest"));
        CHECK_FALSE(hasMessage(parser, "Policy"));
        CHECK_FALSE(hasMessage(parser, "ACM"));
    }
}

TEST_CASE("The FIT table shows a startup module's size in bytes, which its entry counts in units of 16")
{
    std::vector<std::pair<UINT64, UINT8>> entries;
    entries.push_back(
        std::make_pair((UINT64)topAddress(0x10000, 0x60), (UINT8)INTEL_FIT_TYPE_BIOS_STARTUP_MODULE));
    entries.push_back(std::make_pair((UINT64)topAddress(0x10000, 0x60), (UINT8)INTEL_FIT_TYPE_BIOS_POLICY));
    std::vector<std::string> files;
    files.push_back(ffsFile(0x41, EFI_FV_FILETYPE_RAW, std::string(0x800, 'x')));
    files.push_back(ffsFile(0x46, EFI_FV_FILETYPE_RAW, fitTable(entries, 0x80)));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(topVolume(files, topAddress(0x10000, 0x878)))) == U_SUCCESS);
    const std::vector<std::pair<std::vector<UString>, UModelIndex>> table = parser.getFitTable();
    REQUIRE(table.size() == 3);
    CHECK(table[1].first[1] == UString("00000800h"));
    CHECK(table[2].first[1] == UString("00000080h"));
    const UModelIndex fit = firstItem(model, Types::DirectoryTable);
    REQUIRE(model.rowCount(fit) == 2);
    const std::string info = str(model.info(model.index(0, 0, fit)));
    CHECK(info.find("\nSize: 80h (128)\n") != std::string::npos);
    CHECK((info + "\n").find("\nComponent size: 800h (2048)\n") != std::string::npos);
    CHECK(str(model.info(model.index(1, 0, fit))).find("Component size") == std::string::npos);
}

TEST_CASE("The FIT table shows a startup ACM's size in bytes")
{
    const UINT32 moduleDwords = ACM_V3_HEADER_DWORDS + 0x40;
    const UByteArray image = startupAcmImage(acmV3(moduleDwords, 4 * moduleDwords));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const std::vector<std::pair<std::vector<UString>, UModelIndex>> table = parser.getFitTable();
    REQUIRE(table.size() == 2);
    CHECK(str(table[1].first[5]).find("Entry point") != std::string::npos);
    CHECK(table[1].first[1] == usprintf("%08Xh", 4 * moduleDwords));
}

TEST_CASE("A startup ACM whose module size can't be real keeps the FIT entry's size")
{
    // A module size 40000000h dwords too large wraps the body size the ACM layout reads to 100h bytes, so the
    // ACM is read, though its module size runs past the image
    const UByteArray image =
        startupAcmImage(acmV3(0x40000000 + ACM_V3_HEADER_DWORDS + 0x40, 4 * ACM_V3_HEADER_DWORDS + 0x100));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const std::vector<std::pair<std::vector<UString>, UModelIndex>> table = parser.getFitTable();
    REQUIRE(table.size() == 2);
    CHECK(str(table[1].first[5]).find("Entry point") != std::string::npos);
    CHECK(table[1].first[1] == UString("00000001h"));
}

TEST_CASE("A FIT startup ACM that runs past the file it starts in is read from the volume")
{
    // The raw file holds only the ACM's header, while the module is 100h bytes longer
    const UByteArray image = startupAcmImage(acmV3(ACM_V3_HEADER_DWORDS + 0x40, 4 * ACM_V3_HEADER_DWORDS));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK_FALSE(hasMessage(parser, "unable to parse ACM"));
    const std::vector<std::pair<std::vector<UString>, UModelIndex>> table = parser.getFitTable();
    REQUIRE(table.size() == 2);
    CHECK(str(table[1].first[5]).find("Entry point") != std::string::npos);
    CHECK(model.type(table[1].second) != Types::Volume);
}

TEST_CASE("A file with the fixed attribute is pinned, unless its bytes are decompressed")
{
    std::vector<std::string> files;
    files.push_back(ffsFile(0x41, EFI_FV_FILETYPE_RAW, std::string(16, 'x'), FFS_ATTRIB_FIXED));
    files.push_back(ffsFile(0x42, EFI_FV_FILETYPE_RAW, std::string(16, 'y')));
    files.push_back(ffsFile(0x43, EFI_FV_FILETYPE_FREEFORM,
                            lzmaSection(std::string(compressedFixedFile, sizeof(compressedFixedFile) - 1))));
    const UByteArray image = toBytes(ffsVolume(files));

    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex volume = firstItem(model, Types::Volume);
    REQUIRE(model.rowCount(volume) >= 3);
    const std::vector<PIN_RECORD> pins = pinsOf(model, model.index(0, 0, volume));
    REQUIRE(pins.size() == 1);
    CHECK(pins[0].reason == PinReasons::FfsFixedAttribute);
    CHECK(pins[0].detail == 0);
    CHECK(pinsOf(model, model.index(1, 0, volume)).empty());

    // The decompressed file has the attribute as well, and no pin: nothing there runs from flash
    const UModelIndex innerVolume = firstItem(model, Types::Volume, model.index(2, 0, volume));
    REQUIRE(model.rowCount(innerVolume) >= 1);
    const UModelIndex innerFile = model.index(0, 0, innerVolume);
    REQUIRE(model.compressed(innerFile));
    CHECK(((UINT8)model.header(innerFile)[19] & FFS_ATTRIB_FIXED) != 0);
    // The only other pin is the outer volume's, which the firmware finds by its address
    CHECK(countPins(model) == 2);
    CHECK(pinsOf(model, volume).size() == 1);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("An AMI ROM hole file is pinned, once per reason")
{
    std::vector<std::string> files;
    files.push_back(ffsFileWithGuid(std::string(AMI_ROM_HOLE_FILE_GUID_0.constData(), 16), EFI_FV_FILETYPE_RAW,
                                    std::string(16, '\0')));
    files.push_back(ffsFileWithGuid(std::string(AMI_ROM_HOLE_FILE_GUID_1.constData(), 16), EFI_FV_FILETYPE_RAW,
                                    std::string(16, '\0'), FFS_ATTRIB_FIXED));
    const UByteArray image = toBytes(ffsVolume(files));

    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex volume = firstItem(model, Types::Volume);
    REQUIRE(model.rowCount(volume) >= 2);
    const std::vector<PIN_RECORD> romHole = pinsOf(model, model.index(0, 0, volume));
    REQUIRE(romHole.size() == 1);
    CHECK(romHole[0].reason == PinReasons::RomHole);
    const std::vector<PIN_RECORD> fixedRomHole = pinsOf(model, model.index(1, 0, volume));
    REQUIRE(fixedRomHole.size() == 2);
    CHECK(fixedRomHole[0].reason == PinReasons::FfsFixedAttribute);
    CHECK(fixedRomHole[1].reason == PinReasons::RomHole);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

// Fletcher-32 over 16-bit words, the checksum of AMD directory tables
static UINT32 fletcher32(const std::string & bytes)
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

// An AMD directory table with its entries, additional info and checksum
static std::string amdDirectory(const UINT32 cookie, const std::vector<std::string> & entries,
                                const UINT32 additionalInfo = 0)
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

// Puts an empty PSP directory at 21000h and a BIOS directory of the entries at 22000h into a 256 KB image at
// FFFC0000h, with the embedded firmware structure pointing at both
static void placeAmdDirectories(std::string & image, const std::vector<std::string> & biosEntries,
                                const UINT32 biosDirectoryInfo = 0)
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

static UModelIndex firstOfSubtype(const TreeModel & model, const UINT8 type, const UINT8 subtype,
                                  const UModelIndex & index = UModelIndex())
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

static std::string embeddedFirmwareInfo(const TreeModel & model)
{
    return str(model.info(firstOfSubtype(model, Types::DirectoryTable, Subtypes::FirmwareEntryTable)));
}

// An image slot header of a primary slot whose PSP L2 directory is at the address, with a right checksum
static std::string amdSlotHeader(const UINT32 l2Address)
{
    std::string ish(0x20, '\0');
    put(ish, 4, 0xFFFFFFFF, 4);
    put(ish, 0x10, l2Address, 4);
    put(ish, 0x18, 0x1000, 4);
    put(ish, 0, fletcher32(ish.substr(4)), 4);
    return ish;
}

// A PSP directory entry of the type and size at the physical address
static std::string pspEntry(const UINT8 type, const UINT32 size, const UINT64 address)
{
    std::string entry(16, '\0');
    entry[0] = (char)type;
    put(entry, 4, size, 4);
    put(entry, 8, address, 8);
    return entry;
}

TEST_CASE(
    "An embedded firmware table with data in front needs a known offset and a directory with a valid checksum")
{
    const struct {
        UINT32 tableOffset;
        bool dataInFront;
        bool validChecksum;
        bool amd;
    } cases[] = {
        { 0x20000, false, true, true },  { 0x20000, false, false, true }, { 0x20000, true, true, true },
        { 0x20000, true, false, false }, { 0x28000, true, true, false },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string image(0x40000, '\xFF');
        placeAmdDirectories(image, std::vector<std::string>());
        if (!cases[i].validChecksum)
            put(image, 0x21004, 0x12345678, 4);
        if (cases[i].tableOffset != AMD_EMBEDDED_FIRMWARE_OFFSET) {
            image.replace(cases[i].tableOffset, 0x50, image.substr(AMD_EMBEDDED_FIRMWARE_OFFSET, 0x50));
            image.replace(AMD_EMBEDDED_FIRMWARE_OFFSET, 0x50, std::string(0x50, '\xFF'));
        }
        if (cases[i].dataInFront)
            put(image, cases[i].tableOffset - 4, 0x12345678, 4);
        TreeModel model;
        FfsParser parser(&model);
        // Without its firmware table the image holds nothing to parse
        CHECK((parser.parse(toBytes(image)) == U_SUCCESS) == cases[i].amd);
        CHECK(countItems(model, Types::DirectoryTable) == (cases[i].amd ? 3 : 0));
    }
}

TEST_CASE("Unused pointers of the embedded firmware structure name no directory, and are not taken for one")
{
    std::string image(0x40000, '\xFF');
    placeAmdDirectories(image, std::vector<std::string>());
    put(image, AMD_EMBEDDED_FIRMWARE_OFFSET + offsetof(AMD_EMBEDDED_FIRMWARE, BIOS0_Entry), 0, 4);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(image)) == U_SUCCESS);
    const std::string info = embeddedFirmwareInfo(model);
    CHECK(info.find("NewPSP directory pointer: FFFFFFFFh, not provided\n") != std::string::npos);
    CHECK(info.find("BIOS0 directory pointer: 00000000h, not provided\n") != std::string::npos);
    CHECK(info.find("BIOS1 directory pointer: FFFE2000h, offset 22000h\n") != std::string::npos);
    CHECK(parser.getMessages().empty());
}

TEST_CASE("The embedded firmware structure shows its pointers and generation, and its tables who names them")
{
    const UINT32 imageAddress = 0xFFFC0000;
    const UINT32 efs = AMD_EMBEDDED_FIRMWARE_OFFSET;
    std::string image(0x40000, '\xFF');
    placeAmdDirectories(image, std::vector<std::string>());
    put(image, efs + offsetof(AMD_EMBEDDED_FIRMWARE, IMC_Firmware), 0, 4);
    put(image, efs + offsetof(AMD_EMBEDDED_FIRMWARE, xHCI_Firmware), imageAddress + 0x30000, 4);
    put(image, efs + offsetof(AMD_EMBEDDED_FIRMWARE, NewPSP_Directory), imageAddress + 0x21000, 4);
    put(image, efs + offsetof(AMD_EMBEDDED_FIRMWARE, BIOS2_Entry), imageAddress + 0x23000, 4);
    put(image, 0x23000, 0x12345678, 4);
    put(image, efs + offsetof(AMD_EMBEDDED_FIRMWARE, EFS_Generation), 0xBC0C0111, 4);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(image)) == U_SUCCESS);
    const std::string info = embeddedFirmwareInfo(model);
    CHECK(info.find("EFS generation: BC0C0111h\nIMC firmware pointer: 00000000h, not provided\n"
                    "GEC firmware pointer: FFFFFFFFh, not provided\n"
                    "xHCI firmware pointer: FFFF0000h, offset 30000h\n"
                    "PSP directory pointer: FFFE1000h, offset 21000h\n"
                    "NewPSP directory pointer: FFFE1000h, offset 21000h\n")
          != std::string::npos);
    // A pointer to anything but a table is an error, and one to nothing at all is only a fact
    CHECK(info.find("BIOS2 directory pointer: FFFE3000h, no directory at offset 23000h\n") != std::string::npos);
    CHECK(messageLevel(parser, "BIOS2 directory table is invalid (FFFE3000h)") == MessageLevels::Error);
    CHECK_FALSE(hasMessage(parser, "firmware at offset"));
    CHECK_FALSE(hasMessage(parser, "directory table at offset"));
    CHECK_FALSE(hasMessage(parser, "generation"));

    const UModelIndex psp = firstOfSubtype(model, Types::DirectoryTable, Subtypes::PSPDirectory);
    CHECK(str(model.text(psp)) == "FET NewPSP");
    CHECK(str(model.info(psp)).find("FET pointer: PSP\nFET pointer: NewPSP") != std::string::npos);
}

TEST_CASE("A/B recovery entries and the backup pointer lead to image slot headers, which have no cookie")
{
    // The PSP directory at 21000h names the slot headers at 24000h and 25000h, each leading to a PSP L2
    // directory, and the structure's backup pointer names the first slot header too
    const UINT32 imageAddress = 0xFFFC0000;
    std::string image(0x40000, '\xFF');
    placeAmdDirectories(image, std::vector<std::string>());
    std::vector<std::string> entries;
    entries.push_back(pspEntry(AMD_FW_RECOVERYAB_A, 0x20, imageAddress + 0x24000));
    entries.push_back(pspEntry(AMD_FW_RECOVERYAB_B, 0x20, imageAddress + 0x25000));
    const std::string psp = amdDirectory(AMD_PSP_DIRECTORY_HEADER_SIGNATURE, entries);
    image.replace(0x21000, psp.size(), psp);
    const std::string l2 = amdDirectory(AMD_PSPL2_DIRECTORY_HEADER_SIGNATURE, std::vector<std::string>());
    image.replace(0x26000, l2.size(), l2);
    image.replace(0x27000, l2.size(), l2);
    image.replace(0x24000, 0x20, amdSlotHeader(imageAddress + 0x26000));
    image.replace(0x25000, 0x20, amdSlotHeader(imageAddress + 0x27000));
    put(image, AMD_EMBEDDED_FIRMWARE_OFFSET + offsetof(AMD_EMBEDDED_FIRMWARE, BackupPSP_Directory),
        imageAddress + 0x24000, 4);
    const UByteArray bytes = toBytes(image);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(bytes) == U_SUCCESS);
    CHECK(embeddedFirmwareInfo(model).find("BackupPSP directory pointer: FFFE4000h, offset 24000h\n")
          != std::string::npos);
    CHECK_FALSE(hasMessage(parser, "unsupported cookie"));
    CHECK_FALSE(hasMessage(parser, "failed to parse PSP directory file"));
    CHECK_FALSE(hasMessage(parser, "BackupPSP directory table is invalid"));
    CHECK(ParserInvariants(&model).verify(bytes).empty());
}

TEST_CASE("A backup pointer that leads to erased bytes of a volume is taken for no slot header")
{
    // FFh bytes and 00h bytes both have the Fletcher-32 checksum FFFFFFFFh, which is also what erased flash
    // holds in place of a checksum. The volume around the pointer's target has to stay whole
    const UINT32 imageAddress = 0xFFFC0000;
    const char fills[] = { '\xFF', '\x00' };
    for (size_t i = 0; i < sizeof(fills); i++) {
        CAPTURE(i);
        std::string image(0x40000, '\xFF');
        placeAmdDirectories(image, std::vector<std::string>());
        const std::string volume = ffsVolume(
            std::vector<std::string>(1, ffsFile(0x51, EFI_FV_FILETYPE_RAW, std::string(0x2000, fills[i]))));
        image.replace(0x30000, volume.size(), volume);
        image.replace(0x31000, 4, std::string(4, '\xFF'));
        put(image, AMD_EMBEDDED_FIRMWARE_OFFSET + offsetof(AMD_EMBEDDED_FIRMWARE, BackupPSP_Directory),
            imageAddress + 0x31000, 4);
        const UByteArray bytes = toBytes(image);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(bytes) == U_SUCCESS);
        CHECK(firstItem(model, Types::Volume).isValid());
        CHECK(embeddedFirmwareInfo(model).find(
                  "BackupPSP directory pointer: FFFF1000h, no directory at offset 31000h\n")
              != std::string::npos);
        CHECK_FALSE(hasMessage(parser, "BackupPSP directory table is invalid"));
        CHECK(ParserInvariants(&model).verify(bytes).empty());
    }
}

// A 256 KB AMD image whose BIOS directory names one BIOS image that the PSP decompresses to the destination:
// the zlib data of a volume with a file of the fixed attribute, behind a header of 100h bytes. The data is a
// file of its own, or the body of an AMD zlib GUIDed section in a volume of the image. Like a real BIOS image,
// the volume is larger than its compressed form. The BIOS directory's header holds the additional info given.
static std::string amdImageWithCompressedBios(const UINT64 destination, const bool inVolume,
                                              const UINT32 biosDirectoryInfo = 0)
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

TEST_CASE("A BIOS image the PSP decompresses keeps its destination, and a fixed file in it is pinned")
{
    for (int inVolume = 0; inVolume < 2; inVolume++) {
        CAPTURE(inVolume);
        const std::string bytes = amdImageWithCompressedBios(0x9BFFFE0, inVolume != 0);
        REQUIRE(!bytes.empty());
        const UByteArray image = toBytes(bytes);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);

        // The data begins in the item the BIOS directory entry points at, or in the section holding that place
        const UModelIndex bios = inVolume ? firstItem(model, Types::Section, firstItem(model, Types::Volume))
                                          : firstItem(model, Types::PspFile);
        REQUIRE(bios.isValid());
        REQUIRE(!model.hasEmptyUncompressedData(bios));
        PSP_DECOMPRESSION_RECORD pspRecord = { };
        REQUIRE(model.record(bios, pspRecord));
        CHECK(pspRecord.destination == 0x9BFFFE0);

        const UModelIndex file = firstItem(model, Types::File, bios);
        REQUIRE(file.isValid());
        REQUIRE(model.compressed(file));
        const std::vector<PIN_RECORD> pins = pinsOf(model, file);
        REQUIRE(pins.size() == 1);
        CHECK(pins[0].reason == PinReasons::FfsFixedAttribute);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("Phoenix hash file ranges are checked without a volume top file, or with one in compressed data only")
{
    const std::vector<std::pair<UINT32, UINT32>> areas(1, std::make_pair(0u, 0x10000u));
    const std::string compressed =
        zlibSection(ffsSection(EFI_SECTION_FIRMWARE_VOLUME_IMAGE, topVolume(std::vector<std::string>())));
    REQUIRE(!compressed.empty());
    for (int withVtf = 0; withVtf < 2; withVtf++) {
        CAPTURE(withVtf);
        std::vector<std::string> files = phoenixFiles(phoenixFlashMap(areas));
        if (withVtf)
            files.push_back(ffsFile(0x43, EFI_FV_FILETYPE_FREEFORM, compressed));
        const UByteArray image = toBytes(std::string(0x1000, '\xFF') + ffsVolume(files, 0x10000));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(hasMessage(parser, "the last VTF appears inside compressed item") == (withVtf != 0));
        const std::vector<COVERAGE_RECORD> coverage =
            coverageOf(model, model.index(2, 0, firstItem(model, Types::Volume)));
        REQUIRE(coverage.size() == 1);
        CHECK(coverage[0].offset == 0x1060);
        CHECK(coverage[0].verdict == CoverageVerdicts::Valid);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE(
    "Protected ranges given by address are checked without a volume top file only where an AMD bank maps them")
{
    // The volume with the hash file ends both images at 4 GB, but only the AMD one says so
    const std::string volume = ffsVolume(amiV2HashedFiles(false), 0x10000);
    for (int amd = 0; amd < 2; amd++) {
        CAPTURE(amd);
        std::string bytes(0x40000, '\xFF');
        if (amd)
            placeAmdDirectories(bytes, std::vector<std::string>());
        bytes.replace(0x30000, volume.size(), volume);
        const UByteArray image = toBytes(bytes);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(hasMessage(parser, "protected ranges given by address (2) can't be verified") == (amd == 0));
        const UModelIndex hashFile = model.index(1, 0, firstItem(model, Types::Volume));
        const std::vector<COVERAGE_RECORD> coverage = coverageOf(model, model.index(0, 0, hashFile));
        REQUIRE(coverage.size() == (amd ? 2 : 0));
        if (amd) {
            CHECK(coverage[0].offset == 0x30060);
            CHECK(coverage[0].verdict == CoverageVerdicts::Valid);
            CHECK(coverage[1].verdict == CoverageVerdicts::Invalid);
        }
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("An AMD image is mapped by its highest volume top file, whatever the order they are parsed in")
{
    // A BIOS directory names the last 8000h bytes of the image as the BIOS binary, which is parsed before the
    // volume at 28000h, a copy for recovery. Both end in a volume top file, and only the binary ends at 4 GB
    std::string bytes(0x40000, '\xFF');
    const std::string volume = topVolume(std::vector<std::string>(), 0, 0x8000);
    bytes.replace(0x28000, volume.size(), volume);
    bytes.replace(0x38000, volume.size(), volume);
    bytes.replace(0x3FFF0, 3, "\x90\x90\xE9");
    std::string entry(24, '\0');
    entry[0] = (char)AMD_BIOS_BIN;
    put(entry, 2, 0x0001, 2); // reset image
    put(entry, 4, 0x8000, 4);
    put(entry, 8, 0xFFFC0000 + 0x38000, 8);
    put(entry, 16, 0x9D00000, 8);
    placeAmdDirectories(bytes, std::vector<std::string>(1, entry));
    const UByteArray image = toBytes(bytes);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    REQUIRE(countItems(model, Types::PspFile) == 1);
    REQUIRE(countItems(model, Types::Volume) == 2);
    const std::vector<ADDRESS_MAPPING_RECORD> mappings = mappingsOf(model, model.index(0, 0));
    REQUIRE(mappings.size() == 1);
    CHECK(mappings[0].addressDiff == 0x100000000ULL - 0x40000);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("A BIOS binary the PSP copies to RAM doesn't map its AMD image")
{
    // The binary in the middle of the image holds the only volume top file, and the image ends at 4 GB
    std::string bytes(0x40000, '\xFF');
    const std::string volume = topVolume(std::vector<std::string>(), 0, 0x8000);
    bytes.replace(0x28000, volume.size(), volume);
    bytes.replace(0x2FFF0, 3, "\x90\x90\xE9");
    std::string entry(24, '\0');
    entry[0] = (char)AMD_BIOS_BIN;
    put(entry, 2, 0x0001, 2); // reset image
    put(entry, 4, 0x8000, 4);
    put(entry, 8, 0xFFFC0000 + 0x28000, 8);
    put(entry, 16, 0x9D00000, 8);
    placeAmdDirectories(bytes, std::vector<std::string>(1, entry));
    const UByteArray image = toBytes(bytes);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    REQUIRE(countItems(model, Types::PspFile) == 1);
    REQUIRE(countItems(model, Types::Volume) == 1);
    const std::vector<ADDRESS_MAPPING_RECORD> mappings = mappingsOf(model, model.index(0, 0));
    REQUIRE(mappings.size() == 1);
    CHECK(mappings[0].addressDiff == 0x100000000ULL - 0x40000);
    CHECK(parser.getAddressDiff() == 0x100000000ULL - 0x40000);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("Bytes behind the flash of an AMD image don't move its end from 4 GB")
{
    // A 16 MB flash with 410h more bytes after it, with and without a volume top file at the end of the flash
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        std::string bytes(0x1000000, '\xFF');
        const std::string volume = i == 0
            ? topVolume(std::vector<std::string>(), 0, 0x8000)
            : ffsVolume(std::vector<std::string>(
                  1, ffsFile(0x53, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, "data"))));
        bytes.replace(0xFF8000, volume.size(), volume);
        bytes.replace(0xFFFFF0, 3, "\x90\x90\xE9");
        std::string entry(24, '\0');
        entry[0] = (char)AMD_BIOS_BIN;
        put(entry, 2, 0x0001, 2); // reset image
        put(entry, 4, 0x8000, 4);
        put(entry, 8, 0xFFFF8000, 8);
        put(entry, 16, 0x9D00000, 8);
        placeAmdDirectories(bytes, std::vector<std::string>(1, entry));
        const UINT32 efs = AMD_EMBEDDED_FIRMWARE_OFFSET;
        put(bytes, efs + offsetof(AMD_EMBEDDED_FIRMWARE, PSP_Directory), 0xFF021000, 4);
        put(bytes, efs + offsetof(AMD_EMBEDDED_FIRMWARE, BIOS1_Entry), 0xFF022000, 4);
        const UByteArray image = toBytes(bytes + std::string(0x410, 'f'));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        REQUIRE(countItems(model, Types::PspFile) == 1);
        const UModelIndex found = firstItem(model, Types::Volume);
        REQUIRE(found.isValid());
        REQUIRE(model.base(found) == 0xFF8000);
        CHECK(str(model.info(found)).find("Header address: FFFF8000h") != std::string::npos);
        CHECK(parser.getAddressDiff() == 0xFF000000ULL);
        const UModelIndex footer = model.findByBase(0x1000000);
        CHECK(str(model.info(footer)).find("ddress:") == std::string::npos);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

// A 256 KB AMD image whose BIOS directory names 8000h bytes at 24000h as the uncompressed BIOS binary the
// processor starts in. The binary ends with the bytes given, and there is a small volume in its middle
static std::string amdImageWithBiosBinary(const std::string & end)
{
    std::string image(0x40000, '\xFF');
    std::string entry(24, '\0');
    entry[0] = (char)AMD_BIOS_BIN;
    put(entry, 2, 0x0001, 2); // reset image
    put(entry, 4, 0x8000, 4);
    put(entry, 8, 0xFFFC0000 + 0x24000, 8);
    put(entry, 16, 0x9D00000, 8);
    placeAmdDirectories(image, std::vector<std::string>(1, entry));
    const std::string volume = ffsVolume(
        std::vector<std::string>(1, ffsFile(0x53, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, "data"))));
    image.replace(0x28000, volume.size(), volume);
    image.replace(0x2C000 - end.size(), end.size(), end);
    return image;
}

TEST_CASE("A BIOS binary the processor starts in is shown only where it ends in a jump")
{
    // The directory's address is wrong when the data there ends in anything else, and what is there is parsed
    // as if the entry didn't name it
    const UByteArray wrong = toBytes(amdImageWithBiosBinary(std::string(16, '\x5A')));
    TreeModel wrongModel;
    FfsParser wrongParser(&wrongModel);
    REQUIRE(wrongParser.parse(wrong) == U_SUCCESS);
    CHECK(countItems(wrongModel, Types::PspFile) == 0);
    CHECK(messageCount(wrongParser, "no BIOS binary at offset 24000h, the 8000h bytes there don't end in a jump")
          == 1);
    const UModelIndex volume = firstItem(wrongModel, Types::Volume);
    REQUIRE(volume.isValid());
    CHECK(wrongModel.base(volume) == 0x28000);
    CHECK(wrongModel.subtype(wrongModel.parent(volume)) == Subtypes::AmdImage);
    CHECK(ParserInvariants(&wrongModel).verify(wrong).empty());

    const std::string jumps[] = { std::string("\x90\x90\xE9\x13\xFD", 5), std::string("\x0F\x09\xE9\x13\xFD", 5),
                                  std::string("\xEA\xD0\xFF\x00\xF0", 5) };
    for (size_t i = 0; i < sizeof(jumps) / sizeof(jumps[0]); i++) {
        CAPTURE(i);
        const UByteArray right = toBytes(amdImageWithBiosBinary(jumps[i] + std::string(11, '\0')));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(right) == U_SUCCESS);
        const UModelIndex bios = firstItem(model, Types::PspFile);
        REQUIRE(bios.isValid());
        CHECK(model.base(bios) == 0x24000);
        CHECK(model.fullSize(bios) == 0x8000);
        CHECK(messageCount(parser, "no BIOS binary at") == 0);
    }
}

TEST_CASE("A version 1 AMD directory header is 16 bytes, whatever bits 23:20 of its additional info hold")
{
    // Version 1, a header size field of 2, 4 KB erase blocks, physical addresses and a directory of 4 KB
    const std::string bytes = amdImageWithCompressedBios(0x9BFFFE0, false, 0x80200001);
    REQUIRE(!bytes.empty());
    const UByteArray image = toBytes(bytes);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);

    // The checksum covers the 16-byte header and the entry right after it, and the entry names the BIOS image
    CHECK(messageCount(parser, "checksum is invalid") == 0);
    const UModelIndex bios = firstItem(model, Types::PspFile);
    REQUIRE(bios.isValid());
    PSP_DECOMPRESSION_RECORD pspRecord = { };
    CHECK(model.record(bios, pspRecord));
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("An AMD directory header with bit 31 set and address mode 0 states no region")
{
    // The size field of both holds 10h pages. Older directories have bit 31 set too, but other fields below it
    const UINT32 infos[] = { 0x80000010, 0x82000010 };
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        std::string bytes(0x40000, '\xFF');
        placeAmdDirectories(bytes, std::vector<std::string>(), infos[i]);
        const UByteArray image = toBytes(bytes);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex region = firstItem(model, Types::DirectoryRegion);
        CHECK(region.isValid() == (i == 1));
        if (region.isValid())
            CHECK(model.fullSize(region) == 0x10000);
        CHECK((str(model.info(model.findByBase(0x22000))).find("Additional info: 80000010h, of unknown meaning")
               != std::string::npos)
              == (i == 0));
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("An AMD location in flash offset mode at FF000000h or above is a physical address")
{
    // The directory leaves the mode to its entries, and the entry says flash offset but gives the physical
    // address of its file, as BIOS directories of some images do for their APOB data
    const UINT32 imageAddress = 0xFFFC0000;
    std::string bytes(0x40000, '\xFF');
    std::string entry(16, '\0');
    entry[0] = (char)AMD_FW_PSP_SMU_FIRMWARE;
    put(entry, 4, 0x100, 4);
    put(entry, 8, (1ULL << 62) | (imageAddress + 0x24000), 8);
    const std::string directory =
        amdDirectory(AMD_PSP_DIRECTORY_HEADER_SIGNATURE, std::vector<std::string>(1, entry), 0x40000000);
    bytes.replace(0x21000, directory.size(), directory);
    bytes.replace(0x24000, 0x100, std::string(0x100, 'p'));
    put(bytes, AMD_EMBEDDED_FIRMWARE_OFFSET, AMD_EMBEDDED_FIRMWARE_SIGNATURE, 4);
    put(bytes, AMD_EMBEDDED_FIRMWARE_OFFSET + offsetof(AMD_EMBEDDED_FIRMWARE, PSP_Directory),
        imageAddress + 0x21000, 4);
    const UByteArray image = toBytes(bytes);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);

    CHECK_FALSE(hasMessage(parser, "invalid location"));
    const UModelIndex file = firstItem(model, Types::PspFile);
    REQUIRE(file.isValid());
    CHECK(model.base(file) == 0x24000);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("A signed PSP file ends with its signature, also when the size in its header leaves the signature out")
{
    const struct {
        UINT32 romSize;
        UINT32 isSigned;
        UINT32 signatureType;
        UINT32 compressed;
        UINT32 entrySize;
        UINT32 fileSize;
    } cases[] = {
        // The size leaves the signature out, for an RSA-2048 and an RSA-4096 one, and the entry is a larger slot
        { 0x500, 1, 0, 0, 0x600, 0x600 },
        { 0x500, 1, 2, 0, 0x700, 0x700 },
        { 0x500, 1, 0, 0, 0x1000, 0x600 },
        // The size includes the signature
        { 0x600, 1, 0, 0, 0x1000, 0x600 },
        // No signature, a compressed file, an unknown signature type, and no room for a signature in the entry
        { 0x500, 0, 0, 0, 0x600, 0x500 },
        { 0x500, 1, 0, 1, 0x600, 0x500 },
        { 0x500, 1, 5, 0, 0x700, 0x500 },
        { 0x500, 1, 2, 0, 0x600, 0x500 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UINT32 imageAddress = 0xFFFC0000;
        std::string file(0x500, 'p');
        file.replace(0, 0x100, std::string(0x100, '\0'));
        put(file, 0x10, AMD_PSP_FILE_HEADER_SIGNATURE, 4);
        put(file, 0x14, 0x400, 4);
        put(file, 0x30, cases[i].isSigned, 4);
        put(file, 0x34, cases[i].signatureType, 4);
        put(file, 0x48, cases[i].compressed, 4);
        put(file, 0x6C, cases[i].romSize, 4);
        std::string bytes(0x40000, '\xFF');
        const std::string directory =
            amdDirectory(AMD_PSP_DIRECTORY_HEADER_SIGNATURE,
                         std::vector<std::string>(
                             1, pspEntry(AMD_FW_PSP_SMU_FIRMWARE, cases[i].entrySize, imageAddress + 0x24000)));
        bytes.replace(0x21000, directory.size(), directory);
        bytes.replace(0x24000, file.size(), file);
        bytes.replace(0x24500, 0x200, std::string(0x200, '\x5A'));
        put(bytes, AMD_EMBEDDED_FIRMWARE_OFFSET, AMD_EMBEDDED_FIRMWARE_SIGNATURE, 4);
        put(bytes, AMD_EMBEDDED_FIRMWARE_OFFSET + offsetof(AMD_EMBEDDED_FIRMWARE, PSP_Directory),
            imageAddress + 0x21000, 4);
        const UByteArray image = toBytes(bytes);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex item = firstItem(model, Types::PspFile);
        REQUIRE(item.isValid());
        CHECK(model.fullSize(item) == cases[i].fileSize);
        CHECK((str(model.info(item)).find("Entry size: ") != std::string::npos)
              == (cases[i].entrySize != cases[i].fileSize));
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

// The header of a PSP file and its signed data, with a signature of 100h bytes. The size can be left out of the
// header, as some files do
static std::string pspFileWithHeader(const std::string & signedData, const bool withMark, const bool withSize)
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
static std::string amdImageWithPspFile(const std::string & file, const UINT32 entrySize)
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

TEST_CASE("A copy of the embedded firmware structure is shown only where one is or the flash is erased")
{
    const UINT32 imageAddress = 0xFFFC0000;
    const struct {
        std::string data;
        UINT32 size;
        bool shown;
    } cases[] = { { std::string("\xAA\x55\xAA\x55", 4), 0x1000, true },
                  { std::string("\xFF\xFF\xFF\xFF", 4), 0x1000, true },
                  { std::string("\x90\x92\x02\xE0", 4), 0x1000, false },
                  { std::string("\x90\x92\x02\xE0", 4), 0x2000, true } }; // Not the size of the structure
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string bytes(0x40000, '\xFF');
        placeAmdDirectories(bytes, std::vector<std::string>());
        const std::string directory =
            amdDirectory(AMD_PSP_DIRECTORY_HEADER_SIGNATURE,
                         std::vector<std::string>(
                             1, pspEntry(AMD_FW_EMBEDDED_FW_STRUCT, cases[i].size, imageAddress + 0x30000)));
        bytes.replace(0x21000, directory.size(), directory);
        bytes.replace(0x30000, 4, cases[i].data);
        const UByteArray image = toBytes(bytes);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(countItems(model, Types::PspFile) == (cases[i].shown ? 1 : 0));
        CHECK(messageCount(parser, "no embedded firmware structure at offset 30000h, other data is there")
              == (cases[i].shown ? 0 : 1));
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("A PSP directory entry of the SEV driver's type is S3 NV data when no signed file is there")
{
    const UINT32 imageAddress = 0xFFFC0000;
    const struct {
        std::string data;
        const char* name;
    } cases[] = { { pspFileWithHeader(std::string(0x2E00, '\xA1'), true, true), "SEV driver" },
                  { std::string(0x3000, '\xFF'), "S3 NV data" },
                  { std::string(0x3000, '\x09'), "S3 NV data" } };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string bytes(0x40000, '\xFF');
        placeAmdDirectories(bytes, std::vector<std::string>());
        const std::string directory =
            amdDirectory(AMD_PSP_DIRECTORY_HEADER_SIGNATURE,
                         std::vector<std::string>(1, pspEntry(AMD_SEV_DRIVER, 0x3000, imageAddress + 0x30000)));
        bytes.replace(0x21000, directory.size(), directory);
        bytes.replace(0x30000, cases[i].data.size(), cases[i].data);
        const UByteArray image = toBytes(bytes);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(model.name(firstItem(model, Types::PspFile)) == UString(cases[i].name));
        CHECK(model.name(firstItem(model, Types::DirectoryTableEntry)) == UString("1 - ") + cases[i].name);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("A signed PSP file no directory lists is an item")
{
    const std::string data(0x400, '\xA1');
    const struct {
        std::string file;
        UINT32 offset;
        bool withItemBehind;
        UINT32 size; // 0 when it stays padding
    } cases[] = { { pspFileWithHeader(data, true, true), 0x30000, false, 0x600 },
                  { pspFileWithHeader(data, true, false), 0x30100, false, 0x600 },
                  { pspFileWithHeader(data, true, true), 0x23E00, true, 0x200 }, // Cut off by the listed file
                  { pspFileWithHeader(data, false, true), 0x30000, false, 0 },
                  { pspFileWithHeader(data, true, true), 0x30080, false, 0 },
                  { pspFileWithHeader(std::string(), true, true), 0x30000, false, 0 },
                  { pspFileWithHeader(data, true, true).replace(0x6C, 4, "\0\x01\0\0", 4), 0x30000, false, 0 },
                  { pspFileWithHeader(data, true, true).replace(0x6C, 4, "\0\x10\0\0", 4), 0x30000, false, 0 } };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string bytes = amdImageWithPspFile(pspFileWithHeader("listed", true, true), 0x1000);
        bytes.replace(cases[i].offset, cases[i].withItemBehind ? cases[i].size : cases[i].file.size(),
                      cases[i].file.substr(0, cases[i].withItemBehind ? cases[i].size : std::string::npos));
        const UByteArray image = toBytes(bytes);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(countItems(model, Types::PspFile) == (cases[i].size != 0 ? 2 : 1));
        const UModelIndex found = model.findByBase(cases[i].offset);
        if (cases[i].size != 0) {
            CHECK(model.type(found) == Types::PspFile);
            CHECK(model.subtype(found) == Subtypes::UnlistedPspFile);
            CHECK(model.name(found) == UString("Signed PSP file"));
            CHECK(model.base(found) == cases[i].offset);
            CHECK(model.fullSize(found) == cases[i].size);
            CHECK(str(model.info(found)).find("Signed size: 400h (1024)\nCompressed: No\n") != std::string::npos);
            CHECK((str(model.info(found)).find("Size in header: 600h (1536), cut off by the next item\n")
                   != std::string::npos)
                  == cases[i].withItemBehind);
        }
        else {
            CHECK(model.type(found) == Types::Padding);
        }
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("A signed PSP file in a volume of an AMD image stays in its file")
{
    std::string bytes = amdImageWithPspFile(pspFileWithHeader("listed", true, true), 0x1000);
    const std::string volume = ffsVolume(std::vector<std::string>(
        1,
        ffsFile(0x53, EFI_FV_FILETYPE_RAW,
                std::string(0xA0, 'x') + pspFileWithHeader(std::string(0x400, '\xA1'), true, true))));
    bytes.replace(0x30000, volume.size(), volume);
    const UByteArray image = toBytes(bytes);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(countItems(model, Types::PspFile) == 1);
    CHECK(countItems(model, Types::Volume) == 1);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("A compressed BIOS binary no directory lists is unpacked when its stream ends at the stated size")
{
    const std::string listed = amdImageWithCompressedBios(0, false);
    REQUIRE(listed.size() == 0x40000);
    UINT32 streamSize = 0;
    memcpy(&streamSize, listed.data() + 0x23000 + 0x14, 4);
    const std::string binary = listed.substr(0x23000, 0x100 + streamSize);
    const struct {
        UINT32 offset;
        UINT32 position; // Of a byte to change
        char value;
        bool found;
    } cases[] = { { 0x2A000, 0, 0, true },
                  { 0x2A100, 0, 0, false },
                  { 0x2A000, 0x13, 1, false },
                  { 0x2A000, 0x18, 1, false },
                  { 0x2A000, 0x14, (char)(streamSize + 1), false },
                  { 0x2A000, 0x110, (char)~binary[0x110], false } };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string bytes = listed;
        bytes.replace(cases[i].offset, binary.size(), binary);
        if (cases[i].position != 0)
            bytes[cases[i].offset + cases[i].position] = cases[i].value;
        const UByteArray image = toBytes(bytes);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(countItems(model, Types::PspFile) == (cases[i].found ? 2 : 1));
        CHECK(countItems(model, Types::Volume) == (cases[i].found ? 2 : 1));
        const UModelIndex found = model.findByBase(cases[i].offset);
        if (cases[i].found) {
            CHECK(model.type(found) == Types::PspFile);
            CHECK(model.subtype(found) == Subtypes::UnlistedPspFile);
            CHECK(model.name(found) == UString("BIOS binary"));
            CHECK(model.fullSize(found) == binary.size());
            CHECK(model.compressed(found));
            CHECK(str(model.info(found)).find("Compression algorithm: Zlib\nDecompressed size: ")
                  != std::string::npos);
            REQUIRE(model.rowCount(found) == 1);
            const UModelIndex listedFile = firstItem(model, Types::PspFile);
            CHECK(model.name(found) == model.name(listedFile));
            CHECK(model.type(model.index(0, 0, found)) == model.type(model.index(0, 0, listedFile)));
        }
        else {
            CHECK(model.type(found) == Types::Padding);
        }
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("The parts a PSP file lists in its signed data are its children")
{
    for (int i = 0; i < 5; i++) {
        CAPTURE(i);
        const bool withMark = i != 1;
        const bool withSize = i != 2;
        // The table ends with a pair of zeros, or with the signed data
        std::string table(i == 3 ? 0x10 : 0x20, '\0');
        const UINT32 first = 0x200 + (UINT32)table.size();
        put(table, 0, 0, 4); // The first part has number 0
        put(table, 4, first, 4);
        put(table, 8, 0x101D, 4);
        put(table, 12, first + 0x600, 4);
        std::string parts = pspFileWithHeader(std::string(0x400, '\xA1'), withMark, withSize);
        put(parts, 0x48, 1, 4);
        put(parts, 0x50, 0x1234, 4);
        if (i == 4)
            parts = std::string(parts.size(), '\xFF');
        const std::string file = pspFileWithHeader(table, withMark, withSize)
            + parts
            + pspFileWithHeader(std::string(0x300, '\xA2'), withMark, withSize);
        const UByteArray image = toBytes(amdImageWithPspFile(file, i == 0 ? 0x1000 : (UINT32)file.size()));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex item = firstItem(model, Types::PspFile);
        REQUIRE(item.isValid());
        CHECK(model.base(item) == 0x24000);
        CHECK(model.fullSize(item) == file.size());
        CHECK(str(model.info(item)).find("Number of parts: 2\n") != std::string::npos);
        CHECK((str(model.info(item)).find("Entry size: 1000h (4096)") != std::string::npos) == (i == 0));
        REQUIRE(model.rowCount(item) == 3);
        const UModelIndex tableItem = model.index(0, 0, item);
        CHECK(model.type(tableItem) == Types::PspFile);
        CHECK(model.name(tableItem) == UString("Part table"));
        CHECK(model.fullSize(tableItem) == first);
        const UModelIndex firstPart = model.index(1, 0, item);
        CHECK(model.fullSize(firstPart) == 0x600);
        CHECK(model.type(firstPart) == (i == 4 ? Types::Padding : Types::PspFile));
        if (i != 4) {
            CHECK(model.name(firstPart) == model.name(item));
            CHECK(model.text(firstPart) == UString("Part 0h"));
            CHECK(str(model.info(firstPart))
                      .find("Part number: 0h\nSigned size: 400h (1024)\nCompressed: Yes\n"
                            "Uncompressed size: 1234h (4660)\n")
                  != std::string::npos);
        }
        const UModelIndex secondPart = model.index(2, 0, item);
        CHECK(model.text(secondPart) == UString("Part 101Dh"));
        CHECK(model.fullSize(secondPart) == 0x500);
        CHECK(str(model.info(secondPart)).find("Part number: 101Dh\nSigned size: 300h (768)\nCompressed: No\n")
              != std::string::npos);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("Signed data that isn't a table of parts leaves a PSP file whole")
{
    for (int i = 0; i < 4; i++) {
        CAPTURE(i);
        std::string table(0x20, '\0');
        put(table, 0, 0x10, 4);
        put(table, 4, i == 0 ? 0x224 : 0x220, 4); // Not where the first file ends
        put(table, 8, 0x11, 4);
        put(table, 12, i == 1 ? 0x220 : i == 2 ? 0xF80 : 0x820, 4); // Doesn't grow, or no room for a header
        std::string file = pspFileWithHeader(table, true, true)
            + pspFileWithHeader(std::string(0x400, '\xA1'), true, true)
            + pspFileWithHeader(std::string(0x300, '\xA2'), true, true);
        if (i == 3)
            put(file, 0x820 + 0x6C, 0x10000, 4); // The last part runs out of the entry
        const UByteArray image = toBytes(amdImageWithPspFile(file, 0x1000));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex item = firstItem(model, Types::PspFile);
        REQUIRE(item.isValid());
        CHECK(model.rowCount(item) == 0);
        CHECK(model.fullSize(item) == 0x220);
        CHECK(str(model.info(item)).find("Number of parts") == std::string::npos);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

// A TE image section with the given image base and stripped size, a base relocation directory of the given size,
// and some code after the header
static std::string teSection(const UINT64 imageBase, const UINT16 strippedSize, const UINT32 relocationsSize)
{
    std::string te(sizeof(EFI_IMAGE_TE_HEADER), '\0');
    put(te, offsetof(EFI_IMAGE_TE_HEADER, Signature), EFI_IMAGE_TE_SIGNATURE, 2);
    put(te, offsetof(EFI_IMAGE_TE_HEADER, Machine), EFI_IMAGE_FILE_MACHINE_I386, 2);
    put(te, offsetof(EFI_IMAGE_TE_HEADER, StrippedSize), strippedSize, 2);
    put(te, offsetof(EFI_IMAGE_TE_HEADER, ImageBase), imageBase, 8);
    put(te, offsetof(EFI_IMAGE_TE_HEADER, DataDirectory) + 4, relocationsSize, 4);
    return ffsSection(EFI_SECTION_TE, te + std::string(16, '\xC3'));
}

// A PE32 image section with the given image base and characteristics, a base relocation directory of the given
// size, and some code after the headers
static std::string pe32Section(const UINT32 imageBase, const UINT16 characteristics, const UINT32 relocationsSize)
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

// Scrambles a PE image the way some vendors hide one: the DOS signature is erased, then each byte is inverted and
// its nibbles are swapped, except for 33h, 55h, AAh and CCh, which stay as they are
static std::string scrambledPe(std::string pe)
{
    pe.replace(0, 2, 2, '\0');
    for (size_t i = 0; i < pe.size(); i++) {
        const UINT8 byte = (UINT8)pe[i];
        if (byte != 0x33 && byte != 0x55 && byte != 0xAA && byte != 0xCC)
            pe[i] = (char)(UINT8)(0xFF - ((byte >> 4) | (byte << 4)));
    }
    return pe;
}

static std::vector<PIN_RECORD> pinsOfReason(const TreeModel & model, const UModelIndex & index, const UINT8 reason)
{
    std::vector<PIN_RECORD> found;
    const std::vector<PIN_RECORD> pins = pinsOf(model, index);
    for (size_t i = 0; i < pins.size(); i++) {
        if (pins[i].reason == reason)
            found.push_back(pins[i]);
    }
    return found;
}

// A legacy option ROM of 400h bytes: 55 AA, its size in 512-byte blocks, and with pcir a PCI data structure at
// 40h for a network controller, vendor 10ECh and device 8125h
static std::string legacyOptionRom(const bool pcir)
{
    std::string rom(0x400, '\0');
    rom[0] = 0x55;
    rom[1] = (char)0xAA;
    rom[2] = 2;
    if (pcir) {
        put(rom, 0x18, 0x40, 2);
        rom.replace(0x40, 4, "PCIR");
        put(rom, 0x44, 0x10EC, 2);
        put(rom, 0x46, 0x8125, 2);
        rom[0x4F] = 2;
    }
    return rom;
}

TEST_CASE("A scrambled PE image shows the headers it has once unscrambled")
{
    // The image base holds all four byte values that stay as they are
    const std::string pe = pe32Section(0x3355AACC, 0x0102, 0x10).substr(4);
    const std::string body = scrambledPe(pe);
    REQUIRE(body.substr(0, 2) == "\xFF\xFF");
    std::vector<std::string> files(1,
                                   ffsFile(0x41, EFI_FV_FILETYPE_APPLICATION, ffsSection(EFI_SECTION_PE32, body)));
    const UByteArray image = toBytes(ffsVolume(files));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex section = firstItem(model, Types::Section);
    REQUIRE(section.isValid());
    const std::string info = str(model.info(section));
    CHECK(info.find("Scrambled: Yes, bytes are inverted and their nibbles swapped, except 33h, 55h, AAh and CCh\n"
                    "DOS signature: 0000h, erased\nPE signature: 00004550h\nMachine type: x86\n")
          != std::string::npos);
    CHECK(info.find("Characteristics: 0102h") != std::string::npos);
    CHECK(info.find("Image base: 3355AACCh") != std::string::npos);
    CHECK_FALSE(hasMessage(parser, "invalid DOS signature"));
    // The item keeps the bytes of the image, and nothing says it can be rebased, which would break them
    CHECK(model.body(section) == toBytes(body));
    CHECK(model.records(section, RecordKinds::Pe32ImageSection).empty());
    CHECK(model.records(section, RecordKinds::ImageRelocations).empty());
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("A PE32 section is scrambled only if its header leads to a PE signature in it")
{
    const std::string pe = pe32Section(0, 0x0102, 0x10).substr(4);
    std::string otherSignature = pe;
    put(otherSignature, 0x40, EFI_IMAGE_PE_SIGNATURE + 1, 4);
    std::string outside = pe;
    put(outside, offsetof(EFI_IMAGE_DOS_HEADER, e_lfanew), 0xFFFFFFFE, 4);
    const std::string bodies[] = { scrambledPe(otherSignature), scrambledPe(outside),
                                   scrambledPe(pe).substr(0, 0x42) };
    for (size_t i = 0; i < sizeof(bodies) / sizeof(bodies[0]); i++) {
        CAPTURE(i);
        std::vector<std::string> files(
            1, ffsFile(0x41, EFI_FV_FILETYPE_APPLICATION, ffsSection(EFI_SECTION_PE32, bodies[i])));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(ffsVolume(files))) == U_SUCCESS);
        const UModelIndex section = firstItem(model, Types::Section);
        REQUIRE(section.isValid());
        CHECK(hasMessage(parser, "PE32 image with invalid DOS signature"));
        CHECK(str(model.info(section)).find("DOS signature: FFFFh, invalid") != std::string::npos);
        CHECK(str(model.info(section)).find("Scrambled") == std::string::npos);
    }
}

TEST_CASE("A PE32 section with MSI's data or a picture says what it holds")
{
    // A 2 x 2 picture of 24 bits per pixel
    std::string bmp = std::string("BM\x46\0\0\0\0\0\0\0\x36\0\0\0\x28\0\0\0\x02\0\0\0\x02\0\0\0\x01\0\x18\0", 30);
    bmp += std::string(4, '\0') + std::string("\x10\0\0\0", 4) + std::string(16, '\0') + std::string(16, '\x55');
    REQUIRE(bmp.size() == 0x46);
    std::string pack("$MsI$\x02\0", 7);
    for (int i = 1; i <= 2; i++)
        pack += std::string(1, (char)i) + std::string("\0\x46\0\0\0", 5) + bmp;
    const std::string board =
        std::string("$MsI$\x13\x03\x29\x22\x59\x51\x36\0ms7788-0A\0", 23) + std::string(0x40, '\xFF');
    const struct {
        std::string body;
        const char* text;
        const char* info;
    } cases[] = { { pack, "MSI picture pack", "\nPictures: 2\n" },
                  { board, "MSI board data", "\nBoard: ms7788-0A\n" },
                  { bmp, "BMP picture", "\nDimensions: 2 x 2\nBits per pixel: 24\n" },
                  // A pack with bytes behind its last picture, one that ends early, and a board without a name
                  { pack + "x", "", "\nDOS signature: 4D24h, invalid\n" },
                  { pack.substr(0, pack.size() - 1), "", "\nDOS signature: 4D24h, invalid\n" },
                  { std::string("$MsI$\x13\x03\x29\x22\x59\x51\x36\0", 13) + std::string(0x40, '\xFF'), "",
                    "\nDOS signature: 4D24h, invalid\n" },
                  { bmp + "x", "", "\nDOS signature: 4D42h, invalid\n" } };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const bool known = cases[i].text[0] != '\0';
        std::vector<std::string> files(
            1, ffsFile(0x41, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_PE32, cases[i].body)));
        const UByteArray image = toBytes(ffsVolume(files));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex section = firstItem(model, Types::Section);
        REQUIRE(section.isValid());
        CHECK(model.text(section) == UString(cases[i].text));
        CHECK((str(model.info(section)) + "\n").find(cases[i].info) != std::string::npos);
        CHECK(hasMessage(parser, "PE32 image with invalid DOS signature") == !known);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("A PE32 section holding a legacy option ROM says so, with the ROM's size and PCI IDs")
{
    std::vector<std::string> files(
        1, ffsFile(0x41, EFI_FV_FILETYPE_DRIVER, ffsSection(EFI_SECTION_PE32, legacyOptionRom(true))));
    const UByteArray image = toBytes(ffsVolume(files));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex section = firstItem(model, Types::Section);
    REQUIRE(section.isValid());
    CHECK(model.text(section) == UString("Legacy option ROM"));
    CHECK(str(model.info(section))
              .find("DOS signature: AA55h, a legacy option ROM's\nOption ROM size: 02h (400h bytes)\n"
                    "PCI data structure offset: 40h\nVendor ID: 10ECh\nDevice ID: 8125h\nClass code: 020000h")
          != std::string::npos);
    CHECK(hasMessage(parser, "PE32 image section holds a legacy option ROM"));
    CHECK_FALSE(hasMessage(parser, "invalid DOS signature"));
    CHECK(ParserInvariants(&model).verify(image).empty());

    // Without a PCI data structure only the size is known, here more than the section holds
    std::vector<std::string> shortFiles(
        1,
        ffsFile(0x41, EFI_FV_FILETYPE_DRIVER,
                ffsSection(EFI_SECTION_PE32, legacyOptionRom(false).substr(0, 0x100))));
    TreeModel shortModel;
    FfsParser shortParser(&shortModel);
    REQUIRE(shortParser.parse(toBytes(ffsVolume(shortFiles))) == U_SUCCESS);
    const std::string shortInfo = str(shortModel.info(firstItem(shortModel, Types::Section)));
    CHECK(shortInfo.find("Option ROM size: 02h (400h bytes), more than the section holds") != std::string::npos);
    CHECK(shortInfo.find("Vendor ID") == std::string::npos);
}

// The first file of a topVolume begins at 48h, behind the volume header; its first section at 60h, and that
// section's image at 64h, behind the section header
static const size_t firstImageOffset = 0x64;

TEST_CASE("A TE image that runs in place is pinned with its relocations")
{
    std::vector<std::string> files;
    files.push_back(
        ffsFile(0x61, EFI_FV_FILETYPE_FREEFORM, teSection(topAddress(0x10000, firstImageOffset), 0x28, 0x10)));
    files.push_back(ffsFile(0x62, EFI_FV_FILETYPE_FREEFORM, teSection(0, 0x28, 0)));
    const UByteArray image = toBytes(topVolume(files));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex volume = firstItem(model, Types::Volume);
    const UModelIndex inPlace = model.index(0, 0, model.index(0, 0, volume));
    const UModelIndex elsewhere = model.index(0, 0, model.index(1, 0, volume));
    REQUIRE(model.subtype(inPlace) == EFI_SECTION_TE);
    REQUIRE(model.subtype(elsewhere) == EFI_SECTION_TE);

    IMAGE_RELOCATIONS_RECORD relocationsRecord = { };
    REQUIRE(model.record(inPlace, relocationsRecord));
    CHECK(relocationsRecord.relocations == ImageRelocations::Present);
    const std::vector<PIN_RECORD> pins = pinsOfReason(model, inPlace, PinReasons::RunsInPlace);
    REQUIRE(pins.size() == 1);
    CHECK(pins[0].detail == ImageRelocations::Present);

    REQUIRE(model.record(elsewhere, relocationsRecord));
    CHECK(relocationsRecord.relocations == ImageRelocations::None);
    CHECK(pinsOfReason(model, elsewhere, PinReasons::RunsInPlace).empty());
    CHECK(ParserInvariants(&model).verify(image).empty());
}

static size_t countMessages(const FfsParser & parser, const std::string & text, const UModelIndex & index)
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

// A TE image of a volume: how far from where it lies it is linked, by its adjusted or its original image base, its
// stripped size and the size of its relocations. One at 0 has an image base of 0 instead
struct TeImage {
    UINT32 distance;
    bool byOriginal;
    UINT16 strippedSize;
    UINT32 relocationsSize;
    bool atZero;
};

static TeImage teImage(const UINT32 distance)
{
    const TeImage image = { distance, false, 0x1C0, 0x10, false };
    return image;
}

static TeImage teImageAtZero(const UINT32 relocationsSize)
{
    const TeImage image = { 0, false, 0x1C0, relocationsSize, true };
    return image;
}

// A volume of 64 KB that holds the TE images, the given size of free space above it, and a top volume at FFFF0000h
static std::string volumeOfTeImages(const std::vector<TeImage> & images, const UINT32 above)
{
    std::vector<UINT32> bases(images.size(), 1);
    for (int pass = 0; pass < 2; pass++) {
        std::vector<std::string> files;
        for (size_t i = 0; i < images.size(); i++)
            files.push_back(ffsFile((UINT8)(0x70 + i), EFI_FV_FILETYPE_FREEFORM,
                                    teSection(bases[i], images[i].strippedSize, images[i].relocationsSize)));
        const std::string volume = ffsVolume(files, 0x10000);
        if (pass == 1)
            return volume + std::string(above, '\xFF') + topVolume(std::vector<std::string>());
        size_t found = 0;
        for (size_t i = 0; i < images.size(); i++) {
            found = volume.find(std::string("VZ\x4C\x01", 4), found + 1);
            const UINT32 linkedAt = 0xFFFE0000 - above + (UINT32)found + images[i].distance;
            bases[i] = images[i].atZero ? 0
                : images[i].byOriginal  ? linkedAt
                                        : linkedAt - (images[i].strippedSize - 0x28);
        }
    }
    return std::string();
}

// What the parser makes of a volume of TE images
struct TeVolume {
    TreeModel model;
    FfsParser parser;
    UModelIndex volume;
    explicit TeVolume(const std::vector<TeImage> & images, const UINT32 above = 0) : parser(&model)
    {
        const UByteArray image = toBytes(volumeOfTeImages(images, above));
        REQUIRE(parser.parse(image) == U_SUCCESS);
        volume = firstItem(model, Types::Volume);
        REQUIRE(model.base(volume) == 0);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
    UModelIndex image(const int row) const { return model.index(0, 0, model.index(row, 0, volume)); }
    std::string info(const int row) const { return str(model.info(image(row))); }
    UINT8 baseType(const int row) const
    {
        TE_IMAGE_BASE_TYPE_RECORD baseTypeRecord = { };
        REQUIRE(model.record(image(row), baseTypeRecord));
        return baseTypeRecord.imageBaseType;
    }
    bool pinned(const int row) const { return !pinsOfReason(model, image(row), PinReasons::RunsInPlace).empty(); }
    size_t messages(const std::string & text) const { return countMessages(parser, text, UModelIndex()); }
};

TEST_CASE("TE images of a volume all linked for one other place of it are counted in one message, on the volume")
{
    const TeVolume te(std::vector<TeImage>(3, teImage(0x18000)));
    CHECK(countMessages(te.parser,
                        "all 3 TE images of the volume are linked for it to lie at FFFF8000h, not FFFE0000h",
                        te.volume)
          == 1);
    CHECK(te.messages("checkImageBases") == 1);
    CHECK(te.info(0).find("Image base check: linked to lie at FFFF8064h, not FFFE0064h") != std::string::npos);
    CHECK(te.baseType(0) == EFI_IMAGE_TE_BASE_OTHER);
    CHECK_FALSE(te.pinned(0));
}

TEST_CASE("The only two TE images of a volume are both linked for another place of it")
{
    const TeVolume te(std::vector<TeImage>(2, teImage(0x18000)));
    CHECK(te.messages("both TE images of the volume are linked for it to lie at FFFF8000h, not FFFE0000h") == 1);
    CHECK(te.messages("checkImageBases") == 1);
}

TEST_CASE("TE images linked by their original image bases share a distance whatever their stripped sizes")
{
    std::vector<TeImage> images(3, teImage(0x18000));
    for (size_t i = 0; i < images.size(); i++) {
        images[i].byOriginal = true;
        images[i].strippedSize = (UINT16)(0x1C0 + 8 * i);
    }
    const TeVolume te(images);
    CHECK(te.messages("all 3 TE images of the volume are linked for it to lie at FFFF8000h, not FFFE0000h") == 1);
    CHECK(te.messages("checkImageBases") == 1);
}

TEST_CASE("A TE image that differs from the rest of its volume is reported on its own")
{
    // Two images linked for another place and one linked where it lies
    std::vector<TeImage> moved(3, teImage(0x18000));
    moved[1] = teImage(0);
    const TeVolume mostMoved(moved);
    CHECK(mostMoved.messages("2 of 3 TE images of the volume are linked for it to lie at FFFF8000h, not FFFE0000h")
          == 1);
    CHECK(countMessages(mostMoved.parser, "TE image is linked where it lies, but others of its volume aren't",
                        mostMoved.image(1))
          == 1);
    CHECK(mostMoved.messages("checkImageBases") == 2);
    CHECK(mostMoved.info(1).find("Image base check: linked where it lies") != std::string::npos);
    CHECK(mostMoved.baseType(1) == EFI_IMAGE_TE_BASE_ADJUSTED);
    CHECK(mostMoved.pinned(1));

    // Two images linked where they lie and one linked elsewhere
    std::vector<TeImage> right(3, teImage(0));
    right[1] = teImage(0x18000);
    const TeVolume mostRight(right);
    CHECK(countMessages(mostRight.parser, "TE image is linked to lie at FFFF80BCh, not FFFE00BCh",
                        mostRight.image(1))
          == 1);
    CHECK(mostRight.messages("checkImageBases") == 1);
    CHECK(mostRight.pinned(0));
    CHECK_FALSE(mostRight.pinned(1));

    // Images that share no distance, or one image alone, have no volume message
    std::vector<TeImage> different(2, teImage(0x18000));
    different[1] = teImage(0x28000);
    const TeVolume none(different);
    CHECK(none.messages("TE image is linked to lie at") == 2);
    CHECK(none.messages("checkImageBases") == 2);
    const TeVolume alone(std::vector<TeImage>(1, teImage(0x18000)));
    CHECK(alone.messages("TE image is linked to lie at FFFF8064h, not FFFE0064h") == 1);
    CHECK(alone.messages("checkImageBases") == 1);
}

TEST_CASE("A top swap moves all TE images of a volume by one bit, not some of them")
{
    // Every address of the volume has this bit clear, so all its images are one bit away
    const TeVolume swapped(std::vector<TeImage>(4, teImage(0x10000)));
    CHECK(swapped.messages("checkImageBases") == 0);
    CHECK(swapped.info(0).find("Image base check: linked where it lies after a top swap") != std::string::npos);
    CHECK(swapped.baseType(0) == EFI_IMAGE_TE_BASE_ADJUSTED);
    CHECK(swapped.pinned(0));

    // The images at BCh and 114h have this bit clear and those at 64h and 16Ch have it set, which is no swap
    const TeVolume moved(std::vector<TeImage>(4, teImage(0x40)));
    CHECK(moved.messages("all 4 TE images of the volume are linked for it to lie at FFFE0040h, not FFFE0000h")
          == 1);
    CHECK(moved.messages("checkImageBases") == 1);
    for (int i = 0; i < 4; i++) {
        CHECK(moved.baseType(i) == EFI_IMAGE_TE_BASE_OTHER);
        CHECK_FALSE(moved.pinned(i));
    }
}

TEST_CASE("A top swap exchanges only the two topmost blocks, of 64 KB to 8 MB")
{
    // The volume at FFFC0000h lies below the two topmost blocks of 64 KB
    const TeVolume below(std::vector<TeImage>(3, teImage(0x10000)), 0x20000);
    CHECK(below.messages("all 3 TE images of the volume are linked for it to lie at FFFD0000h, not FFFC0000h")
          == 1);
    CHECK(below.baseType(0) == EFI_IMAGE_TE_BASE_OTHER);
    CHECK_FALSE(below.pinned(0));

    const TeVolume small(std::vector<TeImage>(1, teImage(0x2000)));
    CHECK(small.messages("TE image is linked to lie at FFFE2064h, not FFFE0064h") == 1);
    CHECK(small.baseType(0) == EFI_IMAGE_TE_BASE_OTHER);
    CHECK_FALSE(small.pinned(0));

    const TeVolume largest(std::vector<TeImage>(3, teImage(0U - 0x800000)));
    CHECK(largest.messages("checkImageBases") == 0);
    CHECK(largest.pinned(0));

    // The other half of a 32 MB flash is 16 MB away
    const TeVolume half(std::vector<TeImage>(3, teImage(0U - 0x1000000)));
    CHECK(half.messages("all 3 TE images of the volume are linked for it to lie at FEFE0000h, not FFFE0000h")
          == 1);
    CHECK(half.baseType(0) == EFI_IMAGE_TE_BASE_OTHER);
    CHECK_FALSE(half.pinned(0));
}

TEST_CASE("A TE image linked at 0 is reported only when it has relocations, and counted in its volume's message")
{
    std::vector<TeImage> images(3, teImage(0));
    images[1] = teImageAtZero(0);
    images[2] = teImageAtZero(0x10);
    const TeVolume te(images);
    CHECK(te.info(1).find("Image base check: linked at 0, no relocations") != std::string::npos);
    CHECK(te.info(2).find("Image base check: linked at 0, has relocations") != std::string::npos);
    CHECK(countMessages(te.parser, "TE image is linked at 0, but has relocations", te.image(2)) == 1);
    CHECK(te.messages("checkImageBases") == 1);
    TE_IMAGE_BASE_TYPE_RECORD baseTypeRecord = { };
    CHECK_FALSE(te.model.record(te.image(1), baseTypeRecord));
    CHECK_FALSE(te.pinned(1));

    std::vector<TeImage> moved(3, teImage(0x18000));
    moved[1] = teImageAtZero(0);
    const TeVolume withZero(moved);
    CHECK(withZero.messages(
              "2 of 3 TE images of the volume are linked for it to lie at FFFF8000h, not FFFE0000h (1 at 0)")
          == 1);
    CHECK(withZero.messages("checkImageBases") == 1);
}

TEST_CASE("A PE32 image that runs in place is pinned, one linked elsewhere isn't")
{
    const UINT16 stripped = EFI_IMAGE_FILE_RELOCS_STRIPPED | EFI_IMAGE_FILE_EXECUTABLE_IMAGE;
    std::vector<std::string> files;
    files.push_back(
        ffsFile(0x63, EFI_FV_FILETYPE_FREEFORM, pe32Section(topAddress(0x10000, firstImageOffset), stripped, 0)));
    files.push_back(
        ffsFile(0x64, EFI_FV_FILETYPE_FREEFORM, pe32Section(0x10000000, EFI_IMAGE_FILE_EXECUTABLE_IMAGE, 0x10)));
    const UByteArray image = toBytes(topVolume(files));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex volume = firstItem(model, Types::Volume);
    const UModelIndex inPlace = model.index(0, 0, model.index(0, 0, volume));
    const UModelIndex elsewhere = model.index(0, 0, model.index(1, 0, volume));
    REQUIRE(model.subtype(inPlace) == EFI_SECTION_PE32);
    REQUIRE(model.subtype(elsewhere) == EFI_SECTION_PE32);

    PE32_IMAGE_SECTION_RECORD peRecord = { };
    REQUIRE(model.record(inPlace, peRecord));
    CHECK(peRecord.imageBase == topAddress(0x10000, firstImageOffset));
    IMAGE_RELOCATIONS_RECORD relocationsRecord = { };
    REQUIRE(model.record(inPlace, relocationsRecord));
    CHECK(relocationsRecord.relocations == ImageRelocations::Stripped);
    const std::vector<PIN_RECORD> pins = pinsOfReason(model, inPlace, PinReasons::RunsInPlace);
    REQUIRE(pins.size() == 1);
    CHECK(pins[0].detail == ImageRelocations::Stripped);

    REQUIRE(model.record(elsewhere, peRecord));
    CHECK(peRecord.imageBase == 0x10000000);
    REQUIRE(model.record(elsewhere, relocationsRecord));
    CHECK(relocationsRecord.relocations == ImageRelocations::Present);
    CHECK(pinsOfReason(model, elsewhere, PinReasons::RunsInPlace).empty());
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("A PE32 image linked for its place after a top swap is pinned, one linked one other bit away isn't")
{
    const UINT32 address = topAddress(0x10000, firstImageOffset);
    const UINT32 bases[] = { address - 0x10000, address + 0x2000 };
    const bool pinned[] = { true, false };
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        const std::vector<std::string> files(
            1,
            ffsFile(0x63, EFI_FV_FILETYPE_FREEFORM, pe32Section(bases[i], EFI_IMAGE_FILE_EXECUTABLE_IMAGE, 0x10)));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(topVolume(files))) == U_SUCCESS);
        const UModelIndex pe32 = model.index(0, 0, model.index(0, 0, firstItem(model, Types::Volume)));
        REQUIRE(model.subtype(pe32) == EFI_SECTION_PE32);
        CHECK(pinsOfReason(model, pe32, PinReasons::RunsInPlace).empty() != pinned[i]);
    }
}

// A v2 Intel descriptor of 4 KB with the given regions, as region number and first and last 4 KB block; the other
// regions are unused
static std::string intelDescriptor(const std::vector<std::vector<UINT16>> & regions)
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

static std::vector<UINT16> region(const UINT16 number, const UINT16 first, const UINT16 last)
{
    std::vector<UINT16> entry;
    entry.push_back(number);
    entry.push_back(first);
    entry.push_back(last);
    return entry;
}

// An Intel image of the descriptor in block 0, the ME region in block 1, the BIOS region in blocks 2 and 3 with
// an empty volume, and a Reserved1 region in block 4 when asked for
static std::string intelImage(const bool reserved)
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

TEST_CASE("An ME region of no known layout is reported as one, though its IFWI offsets point past it")
{
    // The ME region at 1000h is 5Ah up to its last byte, so it isn't empty, and both IFWI layouts would find their
    // data partition far past it
    std::string bytes = intelImage(false);
    bytes[0x1FFF] = '\0';
    const UByteArray image = toBytes(bytes);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK_FALSE(hasMessage(parser, "ME region is empty"));
    CHECK(hasMessage(parser, "unknown ME region format"));
    CHECK_FALSE(hasMessage(parser, "too small to fit IFWI"));
}

// The name, offset and size of each item in an Intel image, with what its info says is missing at the end
static std::vector<std::string> imageItems(const std::string & bytes, FfsParser & parser, TreeModel & model)
{
    CHECK(parser.parse(toBytes(bytes)) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(toBytes(bytes)).empty());
    const UModelIndex root = model.index(0, 0);
    REQUIRE(model.subtype(root) == Subtypes::IntelImage);
    std::vector<std::string> items;
    for (int row = 0; row < model.rowCount(root); row++) {
        const UModelIndex item = model.index(row, 0, root);
        std::string line = str(model.name(item) + usprintf(" %Xh %Xh", model.offset(item), model.fullSize(item)));
        const std::string info = str(model.info(item));
        const size_t missing = info.find("Missing at the end: ");
        if (missing != std::string::npos)
            line += ", missing " + info.substr(missing + 20, info.find('\n', missing) - missing - 20);
        items.push_back(line);
    }
    return items;
}

TEST_CASE("An Intel image of which only a part is in the file shows the regions that are there")
{
    // The ME region is in blocks 1 and 2, the BIOS region in blocks 3 to 6 and region 13 in blocks 7 and 8
    std::vector<std::vector<UINT16>> regions;
    regions.push_back(region(0, 0, 0));
    regions.push_back(region(2, 1, 2));
    regions.push_back(region(1, 3, 6));
    regions.push_back(region(13, 7, 8));
    const std::string whole = intelDescriptor(regions)
        + std::string(0x2000, '\x5A')
        + ffsVolume(std::vector<std::string>(), 0x4000)
        + std::string(0x2000, '\x5A');
    const struct {
        size_t size;
        const char* items;
        size_t outside;  // Messages about regions that aren't in the file at all
        const char* cut; // The region that goes on behind its end, or NULL
    } cases[] = {
        { 0x9000,
          "Descriptor region 0h 1000h|ME region 1000h 2000h|BIOS region 3000h 4000h|Reserved1 region 7000h 2000h|",
          0, NULL },
        { 0x8000,
          "Descriptor region 0h 1000h|ME region 1000h 2000h|BIOS region 3000h 4000h|"
          "Reserved1 region 7000h 1000h, missing 1000h (4096)|",
          0, "Reserved1" },
        { 0x7000, "Descriptor region 0h 1000h|ME region 1000h 2000h|BIOS region 3000h 4000h|", 1, NULL },
        { 0x4800,
          "Descriptor region 0h 1000h|ME region 1000h 2000h|BIOS region 3000h 1800h, missing 2800h (10240)|", 1,
          "BIOS" },
        { 0x3000, "Descriptor region 0h 1000h|ME region 1000h 2000h|", 2, NULL },
        { 0x2000, "Descriptor region 0h 1000h|ME region 1000h 1000h, missing 1000h (4096)|", 2, "ME" },
        { 0x1000, "Descriptor region 0h 1000h|", 3, NULL },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        const std::vector<std::string> items = imageItems(whole.substr(0, cases[i].size), parser, model);
        std::string all;
        for (size_t k = 0; k < items.size(); k++)
            all += items[k] + "|";
        CHECK(all == cases[i].items);
        const std::string hint = " the opened image. If your system uses dual-chip storage, please append";
        CHECK(messageCount(parser, "region is located outside of" + hint) == cases[i].outside);
        CHECK(messageCount(parser, "region goes on behind the end of" + hint) == (cases[i].cut ? 1 : 0));
        if (cases[i].cut)
            CHECK(hasMessage(parser, std::string(": ") + cases[i].cut + " region goes on behind the end of"));
    }
}

TEST_CASE("The flash of an Intel image without the end of its BIOS region still ends at 4 GB")
{
    // The BIOS region is in blocks 2 to 5, and the file ends after block 3 with a volume that has a VTF of its
    // own, which isn't the one the processor starts from
    std::vector<std::vector<UINT16>> regions;
    regions.push_back(region(2, 1, 1));
    regions.push_back(region(1, 2, 5));
    const std::string bytes =
        intelDescriptor(regions) + std::string(0x1000, '\x5A') + topVolume(std::vector<std::string>(), 0, 0x2000);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(bytes)) == U_SUCCESS);
    const std::vector<ADDRESS_MAPPING_RECORD> mappings = mappingsOf(model, model.index(0, 0));
    REQUIRE(mappings.size() == 1);
    CHECK(mappings[0].addressDiff == 0x100000000ULL - 0x6000);
    CHECK(parser.getAddressDiff() == 0x100000000ULL - 0x6000);
}

TEST_CASE("A cut Intel image whose last VTF leads to a FIT is mapped by that VTF")
{
    // A dump that lacks bytes near its start ends with the real VTF, and the descriptor puts the flash end past it
    std::vector<std::vector<UINT16>> regions;
    regions.push_back(region(2, 1, 1));
    regions.push_back(region(1, 2, 5));
    const std::vector<std::string> files(
        1, ffsFile(0x63, EFI_FV_FILETYPE_RAW, fitTable(std::vector<std::pair<UINT64, UINT8>>())));
    const size_t fitOffset = topVolume(files, 0, 0x2000).find("_FIT_");
    const std::string bytes = intelDescriptor(regions)
        + std::string(0x1000, '\x5A')
        + topVolume(files, (UINT32)(0x100000000ULL - 0x2000 + fitOffset), 0x2000);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(bytes)) == U_SUCCESS);
    CHECK(parser.getAddressDiff() == 0x100000000ULL - 0x4000);
    CHECK(parser.getFitTable().size() > 0);
}

TEST_CASE("A descriptor with a BIOS region as long as the image is Gigabyte's only if that region starts at 0")
{
    // Gigabyte's descriptor gives the BIOS region the whole flash, and it starts where the ME region ends
    std::vector<std::vector<UINT16>> regions;
    regions.push_back(region(2, 1, 1));
    regions.push_back(region(1, 0, 3));
    const std::string contents = std::string(0x1000, '\x5A') + ffsVolume(std::vector<std::string>(), 0x2000);
    TreeModel model;
    FfsParser parser(&model);
    std::vector<std::string> items = imageItems(intelDescriptor(regions) + contents, parser, model);
    REQUIRE(items.size() == 3);
    CHECK(items[2] == "BIOS region 2000h 2000h");

    // The first of two chips can be as long as the BIOS region in the second one
    regions[1] = region(1, 4, 7);
    TreeModel halfModel;
    FfsParser halfParser(&halfModel);
    items = imageItems(intelDescriptor(regions) + contents, halfParser, halfModel);
    REQUIRE(items.size() == 3);
    // So its volume is in no region
    CHECK(items[2] == "8C8CE578-8A3D-4F1C-9935-896185C32DD3 2000h 2000h");
    CHECK(messageCount(halfParser, "BIOS region is located outside of the opened image") == 1);
}

static size_t pinCount(const TreeModel & model, const UModelIndex & index, const UINT8 reason,
                       const UINT8 detail = 0)
{
    size_t count = 0;
    const std::vector<PIN_RECORD> pins = pinsOf(model, index);
    for (size_t i = 0; i < pins.size(); i++) {
        if (pins[i].reason == reason && pins[i].detail == detail)
            count++;
    }
    return count;
}

TEST_CASE("Startup AP data is pinned to its address, not to the padding file it lies in")
{
    const std::vector<std::string> files(
        1,
        ffsFile(0xFF, EFI_FV_FILETYPE_PAD,
                std::string(0x20, '\xFF') + startupApData() + std::string(0x30, '\xFF')));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(topVolume(files))) == U_SUCCESS);
    const UModelIndex data = firstItem(model, Types::StartupApDataEntry);
    REQUIRE(data.isValid());
    CHECK(pinCount(model, data, PinReasons::LocatedByAddress) == 1);
    CHECK(pinCount(model, data.parent(), PinReasons::LocatedByAddress) == 0);
}

TEST_CASE("A volume in the image is pinned to its address, one inside a file isn't")
{
    const std::string inner = ffsVolume(std::vector<std::string>(), 0x1000);
    const std::string file =
        ffsFile(0x71, EFI_FV_FILETYPE_FIRMWARE_VOLUME_IMAGE, ffsSection(EFI_SECTION_FIRMWARE_VOLUME_IMAGE, inner));
    const UByteArray image = toBytes(ffsVolume(std::vector<std::string>(1, file), 0x3000));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex outer = firstItem(model, Types::Volume);
    REQUIRE(outer.isValid());
    const UModelIndex nested = firstItem(model, Types::Volume, model.index(0, 0, outer));
    REQUIRE(nested.isValid());
    CHECK(pinCount(model, outer, PinReasons::LocatedByAddress) == 1);
    CHECK(pinCount(model, nested, PinReasons::LocatedByAddress) == 0);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

static std::vector<VOLUME_COPY_RECORD> copiesOf(const TreeModel & model, const UModelIndex & index)
{
    std::vector<VOLUME_COPY_RECORD> copies;
    const std::vector<ItemRecord> found = model.records(index, RecordKinds::VolumeCopy);
    for (size_t i = 0; i < found.size(); i++) {
        VOLUME_COPY_RECORD copyRecord = { };
        REQUIRE(ByteReader(found[i].data).read(0, copyRecord));
        copies.push_back(copyRecord);
    }
    return copies;
}

TEST_CASE("Volumes that hold the same files are copies of each other, also when relocated by their distance")
{
    const size_t size = 0x1000;
    // The only file lies right after the volume header of 48h bytes, with an address at offset 10h of its body
    const size_t dataChecksum = 0x48 + 0x11;
    const size_t address = 0x48 + 24 + 0x10;
    const struct {
        bool file;
        UINT32 addressStep; // How far the address in the second volume is from the one in the first
        size_t changed;     // A byte of the second volume that differs besides, 0 for none
        bool copy;
        bool relocated;
    } cases[] = {
        { true, 0, 0, true, false },
        { true, 0x1000, dataChecksum, true, true },
        { true, 0x2000, dataChecksum, false, false },
        { true, 0x1000, 0x48 + 24, false, false },
        { true, 0, 0x48 + 24, false, false },
        { false, 0, 0, false, false },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string body(0x40, 'x');
        put(body, 0x10, 0xFFE01234, 4);
        std::vector<std::string> files;
        if (cases[i].file)
            files.push_back(ffsFile(0x61, EFI_FV_FILETYPE_RAW, body));
        const std::string first = ffsVolume(files, size);
        std::string second = first;
        if (cases[i].addressStep)
            put(second, address, 0xFFE01234 + cases[i].addressStep, 4);
        if (cases[i].changed)
            second[cases[i].changed] = (char)(second[cases[i].changed] ^ 1);

        const UByteArray image = toBytes(first + second);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex root = model.index(0, 0);
        REQUIRE(model.rowCount(root) == 2);
        for (int v = 0; v < 2; v++) {
            const UModelIndex volume = model.index(v, 0, root);
            REQUIRE(model.type(volume) == Types::Volume);
            const std::vector<VOLUME_COPY_RECORD> copies = copiesOf(model, volume);
            // The line is the last one of the info here, so it ends with the text
            const std::string info = str(model.info(volume)) + "\n";
            REQUIRE(copies.size() == (cases[i].copy ? 1 : 0));
            if (cases[i].copy) {
                CHECK(copies[0].base == (v == 0 ? size : 0));
                CHECK((copies[0].relocated != 0) == cases[i].relocated);
                CHECK(info.find(std::string("\nCopy of the volume at base ")
                                + (v == 0 ? "1000h" : "0h")
                                + (cases[i].relocated ? ", relocated\n" : "\n"))
                      != std::string::npos);
            }
            else {
                CHECK(info.find("Copy of the volume") == std::string::npos);
            }
        }
        CHECK(messageCount(parser, "the image holds copies of 1 volume, 1000h bytes apart")
              == (cases[i].copy ? 1 : 0));
        CHECK(hasMessage(parser, "holds copies") == cases[i].copy);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("The regions of an Intel image are pinned to their address")
{
    const UByteArray image = toBytes(intelImage(false));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex root = model.index(0, 0);
    REQUIRE(model.type(root) == Types::Image);
    REQUIRE(model.subtype(root) == Subtypes::IntelImage);
    REQUIRE(model.rowCount(root) == 3);
    for (int i = 0; i < model.rowCount(root); i++) {
        const UModelIndex regionIndex = model.index(i, 0, root);
        CAPTURE(i);
        REQUIRE(model.type(regionIndex) == Types::Region);
        CHECK(pinCount(model, regionIndex, PinReasons::LocatedByAddress) == 1);
        CHECK(pinsOf(model, regionIndex).size() == 1);
    }
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("A reserved region is not understood")
{
    const UByteArray image = toBytes(intelImage(true));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex root = model.index(0, 0);
    REQUIRE(model.rowCount(root) == 4);
    const UModelIndex reserved = model.index(3, 0, root);
    REQUIRE(model.subtype(reserved) == Subtypes::Reserved1Region);
    CHECK(pinCount(model, reserved, PinReasons::LocatedByAddress) == 1);
    CHECK(pinCount(model, reserved, PinReasons::NotUnderstood, NotUnderstoodCauses::UnknownRegion) == 1);
    CHECK(pinCount(model, model.index(2, 0, root), PinReasons::NotUnderstood) == 0);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

// The descriptor region's info of an Intel image
static std::string regionInfo(const std::string & bytes, FfsParser & parser, TreeModel & model)
{
    const UByteArray image = toBytes(bytes);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex descriptor = model.index(0, 0, model.index(0, 0));
    REQUIRE(model.subtype(descriptor) == Subtypes::DescriptorRegion);
    return str(model.info(descriptor));
}

// The descriptor region's info of an Intel image whose descriptor dword at the given offset is changed
static std::string descriptorInfo(const size_t offset, const UINT32 value, FfsParser & parser, TreeModel & model,
                                  const std::string & entry = std::string())
{
    std::string bytes = intelImage(false);
    put(bytes, offset, value, 4);
    bytes.replace(0xFF0, entry.size(), entry);
    return regionInfo(bytes, parser, model);
}

TEST_CASE("A flash chip that isn't in the table is named by its maker, when the first byte of its ID tells it")
{
    CHECK(str(jedecIdToUString(0xEF, 0x70, 0x19)) == "Winbond W25Q256JV-M");
    CHECK(str(jedecIdToUString(0xEF, 0x4F, 0x18)) == "Unknown Winbond chip");
    CHECK(str(jedecIdToUString(0x9D, 0x7F, 0x7A)) == "Unknown ISSI chip");
    // Two makers use this one, and 7Fh only says that the maker's byte follows
    CHECK(str(jedecIdToUString(0x20, 0xBA, 0x14)) == "Unknown Micron or XMC chip");
    CHECK(str(jedecIdToUString(0x7F, 0x37, 0x20)) == "Unknown");
    CHECK(str(jedecIdToUString(0x55, 0x40, 0x18)) == "Unknown");
}

TEST_CASE("An erased upper map holds no VSCC table")
{
    TreeModel model;
    FfsParser parser(&model);
    const std::string info = descriptorInfo(0xEFC, 0xFFFFFFFF, parser, model);
    CHECK(info.find("Flash chips in VSCC table: none") != std::string::npos);
    CHECK_FALSE(hasMessage(parser, "unknown JEDEC ID"));
}

TEST_CASE("A VSCC table that runs past the descriptor lists no chips and says so")
{
    TreeModel model;
    FfsParser parser(&model);
    // At FF0h, eight dwords long
    const std::string info = descriptorInfo(0xEFC, 0x000008FF, parser, model);
    CHECK(info.find("Flash chips in VSCC table: none") != std::string::npos);
    CHECK(hasMessage(parser, "VSCC table at FF0h, 20h bytes, runs past the descriptor"));
    CHECK_FALSE(hasMessage(parser, "unknown JEDEC ID"));
}

TEST_CASE("A VSCC table that ends with the descriptor is read")
{
    TreeModel model;
    FfsParser parser(&model);
    // At FF0h, four dwords long: two entries, the first one used
    std::string entry(16, '\0');
    put(entry, 0, 0x1840EF, 3);
    const std::string info = descriptorInfo(0xEFC, 0x000004FF, parser, model, entry);
    CHECK(info.find("Flash chips in VSCC table:\nEF4018 (") != std::string::npos);
    CHECK_FALSE(hasMessage(parser, "runs past the descriptor"));
}

TEST_CASE("An erased FLMAP2 holds no processor straps")
{
    TreeModel model;
    FfsParser parser(&model);
    descriptorInfo(0x1C, 0xFFFFFFFF, parser, model);
    const std::string info = str(model.info(model.index(0, 0)));
    CHECK(info.find("\nPROC straps: none") != std::string::npos);
}

// An Intel image with the given count of chipset straps at 100h and one of them set
static std::string intelImageWithStrap(const UINT8 count, const UINT32 offset, const UINT32 value)
{
    std::string bytes = intelImage(false);
    bytes[0x1A] = 0x10;
    bytes[0x1B] = (char)count;
    bytes.replace(0x100, 4 * (size_t)count, std::string(4 * (size_t)count, '\0'));
    put(bytes, 0x100 + offset, value, 4);
    return bytes;
}

TEST_CASE("The top swap block size comes from the strap that the count of the straps tells")
{
    const struct {
        UINT8 count;
        UINT32 offset;
        UINT32 value;
        const char* info;
    } cases[] = {
        { 11, 0x8, 0x2, "256 KB, PCH strap 8h: 00000002h" },
        { 11, 0x8, 0x3, "reserved value 3, PCH strap 8h: 00000003h" },
        { 18, 0x0, 0x40000000, "256 KB, PCH strap 0h: 40000000h" },
        { 21, 0x0, 0x80000000, "1 MB, PCH strap 0h: 80000000h" },
        { 21, 0x0, 0xA0000000, "reserved value 5, PCH strap 0h: A0000000h" },
        { 66, 0xF0, 0x20, "256 KB, PCH strap F0h: 00000020h" },
        { 70, 0x4C, 0x70, "8 MB, PCH strap 4Ch: 00000070h" },
        { 130, 0xF8, 0xF, "64 KB, PCH strap F8h: 0000000Fh" },
        { 154, 0x1D0, 0x30, "512 KB, PCH strap 1D0h: 00000030h" },
        { 5, 0x10, 0x30, NULL },
        { 90, 0x38, 0x20, NULL },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        const std::string info =
            regionInfo(intelImageWithStrap(cases[i].count, cases[i].offset, cases[i].value), parser, model);
        if (cases[i].info)
            CHECK(info.find(std::string("\nTop swap block size: ") + cases[i].info) != std::string::npos);
        else
            CHECK(info.find("op swap block size") == std::string::npos);
    }
}

TEST_CASE("Two layouts of 90 straps keep the top swap block size in different ones")
{
    for (int layout = 1; layout <= 2; layout++) {
        CAPTURE(layout);
        std::string bytes = intelImageWithStrap(90, layout == 1 ? 0x148 : 0x38, 0x20);
        put(bytes, 0x104, layout << 8, 4);
        TreeModel model;
        FfsParser parser(&model);
        const std::string info = regionInfo(bytes, parser, model);
        CHECK(info.find(layout == 1 ? "256 KB, PCH strap 148h" : "256 KB, PCH strap 38h") != std::string::npos);
    }
}

TEST_CASE("Descriptors with 179 straps have a top swap block size for the processor and one for the chipset")
{
    std::string bytes = intelImageWithStrap(179, 0x150, 0x10);
    // 58 processor straps at 400h
    put(bytes, 0x1C, 0x3A40, 4);
    put(bytes, 0x400 + 0x70, 0x60, 4);
    TreeModel model;
    FfsParser parser(&model);
    const std::string info = regionInfo(bytes, parser, model);
    CHECK(info.find("\nTop swap block size: 4 MB, processor strap 70h: 00000060h") != std::string::npos);
    CHECK(info.find("\nChipset top swap block size: 128 KB, PCH strap 150h: 00000010h") != std::string::npos);

    // A processor with fewer straps has no known size, and the chipset's doesn't stand for it
    put(bytes, 0x1C, 0x0540, 4);
    TreeModel shortModel;
    FfsParser shortParser(&shortModel);
    const std::string shortInfo = regionInfo(bytes, shortParser, shortModel);
    CHECK(shortInfo.find("\nTop swap block size") == std::string::npos);
    CHECK(shortInfo.find("\nChipset top swap block size: 128 KB") != std::string::npos);
}

TEST_CASE(
    "A top swap block size that leads to an empty block is reported when the startup code's copy is elsewhere")
{
    const struct {
        UINT8 straps;     // Their layout, 5 is an unknown one
        UINT32 strap;     // Says 64 KB or 256 KB
        UINT32 copy;      // Where the copy of the last 16 bytes ends, from the end of the BIOS region
        char atStrapSize; // The bytes a 64 KB swap would start with
        bool reported;
    } cases[] = {
        { 115, 0x00, 0x40000, '\xFF', true }, { 115, 0x20, 0x40000, '\xFF', false },
        { 115, 0x00, 0, '\xFF', false },      { 115, 0x00, 0x40000, '\x5A', false },
        { 5, 0x00, 0x40000, '\xFF', false },
    };
    const std::string resetVector("\x90\x90\xE9\x43\xF8\x00\x00\x00\x00\x00\x00\x00\x00\x00\xFF\xFF", 16);
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        // The descriptor, a 4 KB ME region and a 512 KB BIOS region
        std::vector<std::vector<UINT16>> regions;
        regions.push_back(region(0, 0, 0));
        regions.push_back(region(2, 1, 1));
        regions.push_back(region(1, 2, 0x81));
        std::string bytes = intelDescriptor(regions) + std::string(0x1000, '\x5A');
        bytes[0x1A] = 0x10;
        bytes[0x1B] = (char)cases[i].straps;
        bytes.replace(0x100, 4 * (size_t)cases[i].straps, std::string(4 * (size_t)cases[i].straps, '\0'));
        put(bytes, 0x100 + 0x68, cases[i].strap, 4);
        std::string bios = ffsVolume(std::vector<std::string>(), 0x2000);
        bios += std::string(0x80000 - bios.size(), '\xFF');
        bios.replace(bios.size() - 0x10010, 16, std::string(16, cases[i].atStrapSize));
        bios.replace(bios.size() - 16, 16, resetVector);
        if (cases[i].copy)
            bios.replace(bios.size() - cases[i].copy - 16, 16, resetVector);
        TreeModel model;
        FfsParser parser(&model);
        (void)regionInfo(bytes + bios, parser, model);
        CHECK(hasMessage(parser,
                         "the top swap block size of 64 KB leads to an empty block, the copy of the startup "
                         "code is 256 KB below the end of the BIOS region")
              == cases[i].reported);
        CHECK(hasMessage(parser, "top swap block size") == cases[i].reported);
    }
}

TEST_CASE("ICH8 to ICH10 swap blocks of 64 KB")
{
    // Their descriptor starts with the signature, and its map follows
    std::string bytes = intelImage(false);
    const std::string map = bytes.substr(0x10, 0x14);
    bytes.replace(0, 0x14, map);
    bytes.replace(0x14, 0x10, std::string(0x10, '\xFF'));
    TreeModel model;
    FfsParser parser(&model);
    CHECK(regionInfo(bytes, parser, model).find("\nTop swap block size: 64 KB, fixed by the chipset")
          != std::string::npos);
}

TEST_CASE("An erased flash master shows as erased, one with every access bit set doesn't")
{
    std::string bytes = intelImage(false);
    // The ME master grants every access, and the EC master at 90h stays erased
    put(bytes, 0x84, 0xFFFFFF00, 4);
    TreeModel model;
    FfsParser parser(&model);
    const std::string info = regionInfo(bytes, parser, model);
    CHECK(info.find("\nME:   FFFh FFFh") != std::string::npos);
    CHECK(info.find("\nEC:   erased") != std::string::npos);
    CHECK(info.find("\nBIOS access table:\n") != std::string::npos);
}

TEST_CASE("An erased BIOS master gives no BIOS access table")
{
    TreeModel model;
    FfsParser parser(&model);
    const std::string info = descriptorInfo(0x80, 0xFFFFFFFF, parser, model);
    CHECK(info.find("\nBIOS: erased") != std::string::npos);
    CHECK(info.find("\nBIOS access table: none, the BIOS master is erased") != std::string::npos);
    CHECK(info.find("\nDesc  ") == std::string::npos);
}

TEST_CASE("An erased master of a legacy descriptor shows as erased")
{
    std::string bytes = intelImage(false);
    // No read clock and the masters 20h after the regions make the descriptor a legacy one
    put(bytes, 0x30, 0, 4);
    put(bytes, 0x18, 0x60 >> 4, 4);
    put(bytes, 0x60, 0x0A0B0000, 4);
    put(bytes, 0x64, 0xFFFFFFFF, 4);
    put(bytes, 0x68, 0, 4);
    TreeModel model;
    FfsParser parser(&model);
    const std::string info = regionInfo(bytes, parser, model);
    CHECK(info.find("\nBIOS: 0Bh 0Ah ME: erased\nGbE:  00h 00h") != std::string::npos);
    CHECK(info.find("\nBIOS access table:\n") != std::string::npos);
}

TEST_CASE("A file with an encrypted volume is taken whole and its data isn't parsed")
{
    for (int i = 0; i < 3; i++) {
        CAPTURE(i);
        // 1000h bytes of data between a header and a field for a signature, of which the file states 99h less
        std::string data(0x1058, '\x53');
        data.replace(0, 4, "BIOS");
        put(data, 4, data.size(), 4);
        data.replace(0x1010, 0x48, std::string(0x48, '\xFF'));
        put(data, 0x1010, 0x20024430, 4);
        put(data, 0x1034, 0x2002, 2);
        if (i == 1)
            data[0x1034] = 3; // Not the second number of a signature
        std::string file = ffsFile(0x75, EFI_FV_FILETYPE_FIRMWARE_VOLUME_IMAGE, data);
        if (i != 2) {
            const std::string header =
                ffsFile(0x75, EFI_FV_FILETYPE_FIRMWARE_VOLUME_IMAGE, data.substr(0, data.size() - 0x99));
            file.replace(0, sizeof(EFI_FFS_FILE_HEADER), header, 0, sizeof(EFI_FFS_FILE_HEADER));
        }
        std::vector<std::string> files;
        files.push_back(file);
        files.push_back(ffsFile(0x76, EFI_FV_FILETYPE_RAW, "abcdefgh"));
        TreeModel model;
        FfsParser parser(&model);
        const UByteArray image = toBytes(ffsVolume(files, 0x2000));
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const UModelIndex index = firstItem(model, Types::File);
        REQUIRE(index.isValid());
        CHECK((str(model.text(index)) == "Encrypted data") == (i != 1));
        CHECK(parser.getMessages().empty() == (i != 1));
        if (i == 1)
            continue;
        CHECK(model.fullSize(index) == file.size());
        CHECK(model.rowCount(index) == 0);
        CHECK(countItems(model, Types::File) == 2);
        const std::string info = str(model.info(index));
        CHECK(info.find("\nEncrypted data size: 1000h (4096)\nEncrypted data signature: ECDSA")
              != std::string::npos);
        CHECK((info.find("\nSize in the file header: FD7h (4055)") != std::string::npos) == (i == 0));
    }
}

TEST_CASE("Files that follow each other without alignment are found")
{
    // The first file has 1Bh bytes, so the second one starts at 63h, five bytes before the aligned place
    const std::string first = ffsFile(0x72, EFI_FV_FILETYPE_RAW, "abc");
    const std::string second = ffsFile(0x73, EFI_FV_FILETYPE_RAW, "defgh");
    const std::string third = ffsFile(0x74, EFI_FV_FILETYPE_RAW, "ijkl");
    for (int i = 0; i < 3; i++) {
        CAPTURE(i);
        std::string volume = ffsVolume(std::vector<std::string>(1, first + second + third), 0x1000);
        if (i == 1) {
            // A file at the aligned place, with bytes in front that make a second header there right as well
            volume.replace(0x63, 5, std::string("\1\2\3\4\0", 5));
            volume.replace(0x68, second.size(), second);
            UINT8 sum = 0;
            for (size_t j = 0; j < sizeof(EFI_FFS_FILE_HEADER) - 1; j++)
                sum = (UINT8)(sum + (j == 17 ? 0 : (UINT8)volume[0x63 + j]));
            volume[0x67] = (char)(0x100 - sum);
            volume.replace(0x68 + second.size(), 0x100, std::string(0x100, '\xFF'));
        }
        // The size in a header with a wrong checksum doesn't tell where the next file starts
        if (i == 2)
            volume[0x48] ^= 1;
        TreeModel model;
        FfsParser parser(&model);
        const UByteArray image = toBytes(volume);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK(hasMessage(parser, "files follow each other without alignment to 8 bytes") == (i == 0));
        CHECK(hasMessage(parser, "invalid header checksum") == (i == 2));
        if (i == 2)
            continue;
        CHECK(countItems(model, Types::File) == (i == 0 ? 3 : 2));
        CHECK(hasMessage(parser, "unexpected bytes found in file alignment area") == (i == 1));
    }
}

TEST_CASE("Data between volumes and odd alignment bytes are not understood")
{
    // A file of 1Bh bytes at 48h leaves five alignment bytes before the next file at 68h
    std::vector<std::string> files;
    files.push_back(ffsFile(0x72, EFI_FV_FILETYPE_RAW, "abc"));
    files.push_back(ffsFile(0x73, EFI_FV_FILETYPE_RAW, "defgh"));
    std::string volume = ffsVolume(files, 0x1000);
    volume.replace(0x63, 5, std::string(5, '\x5A'));
    const UByteArray image = toBytes(volume + std::string(0x100, '\x5A'));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(hasMessage(parser, "unexpected bytes found in file alignment area"));

    const UModelIndex root = model.index(0, 0);
    REQUIRE(model.rowCount(root) == 2);
    const UModelIndex padding = model.index(1, 0, root);
    REQUIRE(model.type(padding) == Types::Padding);
    REQUIRE(model.subtype(padding) == Subtypes::DataPadding);
    CHECK(pinCount(model, padding, PinReasons::NotUnderstood, NotUnderstoodCauses::DataPadding) == 1);

    const UModelIndex volumeIndex = model.index(0, 0, root);
    const UModelIndex odd = model.index(0, 0, volumeIndex);
    REQUIRE(model.type(odd) == Types::File);
    CHECK(pinCount(model, odd, PinReasons::NotUnderstood, NotUnderstoodCauses::AlignmentBytes) == 1);
    CHECK(pinCount(model, model.index(1, 0, volumeIndex), PinReasons::NotUnderstood) == 0);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

// The records of one kind on the regions at or below index
static size_t regionRecords(const TreeModel & model, const UModelIndex & index, const UINT16 kind)
{
    size_t count = 0;
    if (index.isValid() && model.type(index) == Types::Region)
        count += model.records(index, kind).size();
    for (int i = 0; i < model.rowCount(index); i++)
        count += regionRecords(model, model.index(i, 0, index), kind);
    return count;
}

TEST_CASE("An Intel image found by the brute-force search gets no recovery paths")
{
    const std::string file = ffsFile(0x74, EFI_FV_FILETYPE_RAW, intelImage(false));
    const UByteArray image = toBytes(ffsVolume(std::vector<std::string>(1, file), 0x6000));
    TreeModel model;
    FfsParser parser(&model);
    parser.setBruteForce(true);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex found = firstItem(model, Types::Image, firstItem(model, Types::File));
    REQUIRE(found.isValid());
    REQUIRE(model.subtype(found) == Subtypes::IntelImage);
    REQUIRE(model.rowCount(found) == 3);
    CHECK(regionRecords(model, found, RecordKinds::Pin) == 0);
    CHECK(regionRecords(model, found, RecordKinds::RecoveryPath) == 0);
    CHECK(pinCount(model, firstItem(model, Types::Volume), PinReasons::LocatedByAddress) == 1);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("The brute-force search finds no Intel image that is only partly in its data")
{
    const std::string cut = intelImage(false).substr(0, 0x3800);
    const UByteArray image =
        toBytes(ffsVolume(std::vector<std::string>(1, ffsFile(0x74, EFI_FV_FILETYPE_RAW, cut)), 0x6000));
    TreeModel model;
    FfsParser parser(&model);
    parser.setBruteForce(true);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK_FALSE(firstItem(model, Types::Image, firstItem(model, Types::File)).isValid());
}

// The records of one kind on the items at or below index
static size_t recordsBelow(const TreeModel & model, const UModelIndex & index, const UINT16 kind)
{
    size_t count = model.records(index, kind).size();
    for (int i = 0; i < model.rowCount(index); i++)
        count += recordsBelow(model, model.index(i, 0, index), kind);
    return count;
}

TEST_CASE("The boot path of an image found by the brute-force search in a file is no recovery path")
{
    // An Intel image in a raw file, its BIOS region a volume with a volume top file. The normal parse finds that
    // volume in the file's body, so the image is mapped through its top file and the FIT is read from it; the
    // brute-force pass parses the body as an image afterwards. The volume holds an ACM file at 48h, and the FIT
    // file at 160h with its table at 178h
    std::vector<std::vector<UINT16>> regions;
    regions.push_back(region(0, 0, 0));
    regions.push_back(region(2, 1, 1));
    regions.push_back(region(1, 2, 3));
    std::vector<std::pair<UINT64, UINT8>> entries;
    entries.push_back(std::make_pair(topAddress(0x2000, 0x48), (UINT8)INTEL_FIT_TYPE_STARTUP_AC_MODULE));
    std::vector<std::string> files;
    files.push_back(ffsFile(0x47, EFI_FV_FILETYPE_RAW, std::string(0x100, 'a')));
    files.push_back(ffsFile(0x46, EFI_FV_FILETYPE_RAW, fitTable(entries)));
    const std::string found = intelDescriptor(regions)
        + std::string(0x1000, '\x5A')
        + topVolume(files, topAddress(0x2000, 0x178), 0x2000);
    const std::string file = ffsFile(0x75, EFI_FV_FILETYPE_RAW, found);
    const UByteArray image = toBytes(ffsVolume(std::vector<std::string>(1, file), 0x6000));
    TreeModel model;
    FfsParser parser(&model);
    parser.setBruteForce(true);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    REQUIRE(mappingsOf(model, model.index(0, 0)).size() == 1);
    const UModelIndex rawFile = firstItem(model, Types::File);
    const UModelIndex foundImage = model.index(model.rowCount(rawFile) - 1, 0, rawFile);
    REQUIRE(model.type(foundImage) == Types::Image);
    REQUIRE(firstItem(model, Types::Volume, foundImage).isValid());
    CHECK(recordsBelow(model, foundImage, RecordKinds::RecoveryPath) == 0);

    // The FIT names the normal items, which carry the boot path as in a parse without the brute-force mode
    const std::vector<std::pair<std::vector<UString>, UModelIndex>> fit = parser.getFitTable();
    REQUIRE(fit.size() == 2);
    bool removed = false;
    for (UModelIndex i = fit[0].second; i.isValid(); i = i.parent())
        removed = removed || model.action(i) == Actions::Remove;
    CHECK(removed);
    CHECK_FALSE(model.records(fit[0].second, RecordKinds::RecoveryPath).empty());
    // A volume shown twice at one place is no copy of itself
    CHECK(recordsBelow(model, model.index(0, 0), RecordKinds::VolumeCopy) == 0);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

// Every item of the normal tree is at the same place in the brute-force tree, with the same kind, name, range
// and fixed flag. The brute-force tree may hold more: children of normal leaves, and items after normal children
static bool keepsNormalItems(const TreeModel & normal, const UModelIndex & normalIndex, const TreeModel & bf,
                             const UModelIndex & bfIndex)
{
    if (normal.rowCount(normalIndex) > bf.rowCount(bfIndex))
        return false;
    for (int i = 0; i < normal.rowCount(normalIndex); i++) {
        const UModelIndex a = normal.index(i, 0, normalIndex);
        const UModelIndex b = bf.index(i, 0, bfIndex);
        if (normal.type(a) != bf.type(b)
            || normal.subtype(a) != bf.subtype(b)
            || normal.name(a) != bf.name(b)
            || normal.offset(a) != bf.offset(b)
            || normal.fullSize(a) != bf.fullSize(b)
            || normal.fixed(a) != bf.fixed(b)
            || !keepsNormalItems(normal, a, bf, b))
            return false;
    }
    return true;
}

// Parses an image without and with the brute-force mode, and checks that its tree keeps the normal one
static void checkBruteForceKeepsNormalTree(const UByteArray & image, TreeModel & bf, FfsParser & bfParser)
{
    TreeModel normal;
    FfsParser normalParser(&normal);
    REQUIRE(normalParser.parse(image) == U_SUCCESS);
    bfParser.setBruteForce(true);
    REQUIRE(bfParser.parse(image) == U_SUCCESS);
    CHECK(keepsNormalItems(normal, UModelIndex(), bf, UModelIndex()));
    CHECK(ParserInvariants(&bf).verify(image).empty());
}

// An ACPI table of 24h header bytes and a body of zeros, with a valid checksum
static std::string acpiTable(const std::string & signature, const size_t size, const UINT8 revision,
                             const std::string & oemIds, const std::string & oemRevision,
                             const std::string & creatorId, const std::string & creatorRevision)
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

TEST_CASE("The brute-force search takes no text for an ACPI table")
{
    const std::string junk(16, '\x01');
    const std::string revision("\x01\x00\x00\x00", 4);
    const std::string table = acpiTable("SSDT", 0x40, 2, "OEMID TABLE_ID", revision, "INTL", revision);
    // A revision is a number, and one of the two being text still leaves a table
    const std::string textRevision = acpiTable("SSDT", 0x40, 2, "OEMID TABLE_ID", "2026", "INTL", revision);
    const std::string filler = acpiTable("LLLL", 0x4C, 0x0D, "LLLLLLLLLLLLLL", "LLLL", "LLLL", "LLLL");
    const std::string sentence = acpiTable("BOOT", 0x60, 0x1B, "1;31;40m%s() E", "rror", "! Cy", "cles");

    const std::string section =
        ffsSection(0x30, junk + filler + junk + table + junk + sentence + junk + textRevision);
    TreeModel model;
    FfsParser parser(&model);
    parser.setBruteForce(true);
    parser.parse(toBytes(ffsVolume({ ffsFile(0x11, EFI_FV_FILETYPE_FREEFORM, section) })));
    CHECK(countItems(model, Types::AcpiTable) == 2);
}

TEST_CASE("A raw file that repeats its length after the signature holds no ACPI table")
{
    const std::string revision("\x01\x00\x00\x00", 4);
    const std::string table = acpiTable("SSDT", 0x140, 2, "OEMID TABLE_ID", revision, "INTL", revision);
    // Tables built from C leave the IDs, revisions and checksum to the installer
    std::string unfilled("WSMT");
    unfilled.resize(0x140, '\0');
    put(unfilled, 4, 0x140, 4);
    put(unfilled, 8, 1, 1);
    std::string store("NSDB");
    store.resize(0x140, '\0');
    put(store, 4, 0x140, 4);
    put(store, 8, 0x140, 4);

    TreeModel model;
    FfsParser parser(&model);
    parser.parse(toBytes(
        ffsVolume({ ffsFile(0x11, EFI_FV_FILETYPE_RAW, table), ffsFile(0x22, EFI_FV_FILETYPE_RAW, unfilled),
                    ffsFile(0x33, EFI_FV_FILETYPE_RAW, store) })));
    CHECK(countItems(model, Types::AcpiTable) == 2);
}

TEST_CASE("Brute-force mode parses a raw file holding an image normally, then marks those items for removal")
{
    const std::string file = ffsFile(0x74, EFI_FV_FILETYPE_RAW, intelImage(false));
    const UByteArray image = toBytes(ffsVolume(std::vector<std::string>(1, file), 0x6000));
    TreeModel model;
    FfsParser parser(&model);
    checkBruteForceKeepsNormalTree(image, model, parser);

    const UModelIndex rawFile = firstItem(model, Types::File);
    REQUIRE(rawFile.isValid());
    const int rows = model.rowCount(rawFile);
    REQUIRE(rows >= 2);
    for (int i = 0; i + 1 < rows; i++)
        CHECK(model.action(model.index(i, 0, rawFile)) == Actions::Remove);
    const UModelIndex found = model.index(rows - 1, 0, rawFile);
    CHECK(model.type(found) == Types::Image);
    CHECK(model.subtype(found) == Subtypes::IntelImage);
    CHECK(model.offset(found) == model.headerSize(rawFile));
    CHECK(model.action(found) == Actions::NoAction);
}

TEST_CASE("A find inside an image parsed from a raw file leaves the fixed flags of the normal items alone")
{
    // The image's BIOS region holds a section of unknown type 30h with a volume in it, which the search finds
    // after the image is parsed. The descriptor's first bytes, which the image parser skips, read as a section
    // of that type over the whole body, so the normal parse fixes nothing in the raw file. The image is fixed
    const std::string inner = ffsVolume(std::vector<std::string>(
        1, ffsFile(0x22, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, std::string(64, 'x')))));
    const std::string bios =
        ffsVolume(std::vector<std::string>(
                      1, ffsFile(0x11, EFI_FV_FILETYPE_FREEFORM, ffsSection(0x30, std::string(16, 'j') + inner))),
                  0x2000);
    std::vector<std::vector<UINT16>> regions;
    regions.push_back(region(0, 0, 0));
    regions.push_back(region(2, 1, 1));
    regions.push_back(region(1, 2, 3));
    std::string intel = intelDescriptor(regions) + std::string(0x1000, '\x5A') + bios;
    put(intel, 0, (UINT32)intel.size() | 0x30000000, 4);
    const std::string file = ffsFile(0x74, EFI_FV_FILETYPE_RAW, intel);
    const UByteArray image = toBytes(ffsVolume(std::vector<std::string>(1, file), 0x6000));
    TreeModel model;
    FfsParser parser(&model);
    checkBruteForceKeepsNormalTree(image, model, parser);

    const UModelIndex rawFile = firstItem(model, Types::File);
    const UModelIndex found = model.index(model.rowCount(rawFile) - 1, 0, rawFile);
    REQUIRE(model.type(found) == Types::Image);
    CHECK(model.fixed(found));
    CHECK_FALSE(model.fixed(rawFile));
    CHECK(countItems(model, Types::Volume) == 3);
}

TEST_CASE("Brute-force mode parses a raw section holding an image normally, then marks those items for removal")
{
    const std::string file =
        ffsFile(0x74, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, intelImage(false)));
    const UByteArray image = toBytes(ffsVolume(std::vector<std::string>(1, file), 0x6000));
    TreeModel model;
    FfsParser parser(&model);
    checkBruteForceKeepsNormalTree(image, model, parser);

    const UModelIndex rawSection = firstItem(model, Types::Section);
    REQUIRE(rawSection.isValid());
    const int rows = model.rowCount(rawSection);
    REQUIRE(rows >= 1);
    for (int i = 0; i + 1 < rows; i++)
        CHECK(model.action(model.index(i, 0, rawSection)) == Actions::Remove);
    const UModelIndex found = model.index(rows - 1, 0, rawSection);
    CHECK(model.type(found) == Types::Image);
    CHECK(model.action(found) == Actions::NoAction);
}

static size_t recoveryPathCount(const TreeModel & model, const UModelIndex & index, const UINT8 reason)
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

// A volume of the file system GUID given, its body all FFh but for the data given at 100h
static std::string volumeWithDataAt100h(const std::string & guid, const std::string & data)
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

// The header of an FTW store with the size of the write queue after it. Its checksum is made before it is stored
// and the state's valid bit cleared, and includes the reserved bits given
static std::string ftwStoreHeader(const UINT64 queueSize, const size_t queueSizeBytes,
                                  const UINT32 reserved = 0xFFFFFFFF)
{
    std::string header = std::string(NVRAM_MAIN_STORE_VOLUME_GUID.constData(), 16) + std::string(8, '\xFF');
    header += std::string(queueSizeBytes, '\0');
    put(header, 0x14, reserved, 4);
    put(header, 0x18, queueSize, queueSizeBytes);
    const uLong crc = crc32(0, reinterpret_cast<const Bytef*>(header.data()), (uInt)header.size());
    put(header, 0x10, crc, 4);
    header[0x14] &= '\xFE';
    return header;
}

// Makes the header of a volume state that its flash erases to 00h
static void stateErasePolarity0(std::string & volume)
{
    put(volume, 0x2C, 0, 4);
    put(volume, 0x32, 0, 2);
    UINT16 sum = 0;
    for (size_t i = 0; i < 0x48; i += 2)
        sum = (UINT16)(sum + (UINT8)volume[i] + ((UINT8)volume[i + 1] << 8));
    put(volume, 0x32, (UINT16)(0x10000 - sum), 2);
}

TEST_CASE("The erased bytes of an NVRAM volume are free space whatever erase polarity it states")
{
    // An unused VSS store with a free area, then erased bytes up to the end of the volume
    std::string store = std::string("$VSS") + std::string(4, '\0') + "\x5A\xFE" + std::string(6, '\0');
    put(store, 4, 0x100, 4);
    store += std::string(0x100 - store.size(), '\xFF');
    for (int polarity = 0; polarity < 2; polarity++) {
        CAPTURE(polarity);
        std::string volume =
            volumeWithDataAt100h(std::string(NVRAM_MAIN_STORE_VOLUME_GUID.constData(), 16), store);
        if (!polarity)
            stateErasePolarity0(volume);
        const UByteArray image = toBytes(volume);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex index = firstItem(model, Types::Volume);
        REQUIRE(model.rowCount(index) == 3);
        const UModelIndex vss = model.index(1, 0, index);
        REQUIRE(model.type(vss) == Types::VssStore);
        REQUIRE(model.rowCount(vss) == 1);
        CHECK(model.type(model.index(0, 0, vss)) == Types::FreeSpace);
        CHECK(model.type(model.index(2, 0, index)) == Types::FreeSpace);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("The checksum of an FTW header includes the reserved bits, and takes erased bits as set")
{
    const std::string guid(NVRAM_MAIN_STORE_VOLUME_GUID.constData(), 16);
    const struct {
        UINT32 reserved;
        UINT8 clearedState;
        bool polarity;
    } cases[] = {
        { 0xFFFFFFFF, 0, true }, { 0xAFFEBFEF, 0, true },  { 0xFF7BBBBB, 0, true },
        { 0xFFFFFFFF, 2, true }, { 0xFFFFFFFF, 0, false }, { 0xFFFFFFFF, 2, false },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string header = ftwStoreHeader(0x1E0, 8, cases[i].reserved);
        header[0x14] = (char)(header[0x14] & ~cases[i].clearedState);
        std::string volume = volumeWithDataAt100h(guid, header);
        if (!cases[i].polarity)
            stateErasePolarity0(volume);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(volume)) == U_SUCCESS);
        const UModelIndex store = firstItem(model, Types::FtwStore);
        REQUIRE(store.isValid());
        VOLUME_RECORD volumeRecord;
        REQUIRE(model.record(model.parent(store), volumeRecord));
        CHECK((volumeRecord.emptyByte == 0xFF) == cases[i].polarity);
        const std::string info = str(model.info(store));
        const size_t checksum = info.find("Header CRC32: ");
        REQUIRE(checksum != std::string::npos);
        CHECK(info.find("h, valid", checksum) != std::string::npos);
    }
}

TEST_CASE("The state of an FTW store says whether it is valid")
{
    const struct {
        UINT8 state;
        const char* info;
    } cases[] = {
        { 0xFE, "State: FEh, valid\n" },
        { 0xEE, "State: EEh, valid\n" },
        { 0xFC, "State: FCh, marked as invalid\n" },
        { 0xFD, "State: FDh, marked as invalid\n" },
        { 0xFF, "State: FFh, not valid yet\n" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string header = ftwStoreHeader(0x1E0, 8);
        header[0x14] = (char)cases[i].state;
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(
                    volumeWithDataAt100h(std::string(NVRAM_MAIN_STORE_VOLUME_GUID.constData(), 16), header)))
                == U_SUCCESS);
        CHECK(str(model.info(firstItem(model, Types::FtwStore))).find(cases[i].info) != std::string::npos);
    }
}

TEST_CASE("An FTW header written over the 32-bit one of the same store without an erase is told by its checksum")
{
    // Flash keeps the bits that are set in both. The store is the 2000h bytes of the 32-bit one, or 20h more
    const std::string guid(NVRAM_MAIN_STORE_VOLUME_GUID.constData(), 16);
    const std::string over32 = ftwStoreHeader(0x1FE4, 4) + std::string(4, '\xFF');
    for (int sameStore = 0; sameStore < 2; sameStore++) {
        CAPTURE(sameStore);
        std::string header = ftwStoreHeader(sameStore ? 0x1FE0 : 0x2000, 8);
        const UINT32 right = (UINT32)((UINT8)header[0x10]
                                      | (UINT8)header[0x11] << 8
                                      | (UINT8)header[0x12] << 16
                                      | (UINT32)(UINT8)header[0x13] << 24);
        for (size_t i = 0x10; i < 0x14; i++)
            header[i] = (char)(header[i] & over32[i]);
        const UByteArray image = toBytes(volumeWithDataAt100h(guid, header));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(countItems(model, Types::FtwStore) == sameStore);
        CHECK(hasMessage(parser, "FTW store candidate at offset 100h can't be parsed") == (sameStore == 0));
        if (!sameStore)
            continue;
        const std::string info = str(model.info(firstItem(model, Types::FtwStore)));
        CHECK(
            info.find(str(usprintf("h, invalid, should be %08Xh, written over the one of a 32-bit header", right)))
            != std::string::npos);
        CHECK(hasMessage(parser, "FTW store at offset 100h is cut at the end of the volume"));
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("An FTW store that runs past the end of its volume is cut there when its header is valid")
{
    const std::string guid(NVRAM_MAIN_STORE_VOLUME_GUID.constData(), 16);
    const std::string headers[] = { ftwStoreHeader(0x1FE4, 4), ftwStoreHeader(0x1FE0, 8),
                                    ftwStoreHeader(0xFFFFFFFFFFFFFFF0ULL, 8) };
    const char* messages[] = {
        "FTW store at offset 100h is cut at the end of the volume: its write queue is 1FE4h bytes, 1EE4h fit",
        "FTW store at offset 100h is cut at the end of the volume: its write queue is 1FE0h bytes, 1EE0h fit",
        "its write queue is FFFFFFFFFFFFFFF0h bytes, 1EE0h fit",
    };
    for (size_t i = 0; i < 3; i++) {
        CAPTURE(i);
        const UByteArray image = toBytes(volumeWithDataAt100h(guid, headers[i] + "queue"));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex store = firstItem(model, Types::FtwStore);
        REQUIRE(store.isValid());
        CHECK(model.base(store) == 0x100);
        CHECK(model.header(store).size() == (int)headers[i].size());
        CHECK(model.body(store).size() == 0x1F00 - (int)headers[i].size());
        CHECK(str(model.info(store)).find("h, cut at the end of the volume") != std::string::npos);
        CHECK(hasMessage(parser, messages[i]));
        CHECK_FALSE(hasMessage(parser, "can't be parsed"));
        CHECK(ParserInvariants(&model).verify(image).empty());
    }

    // With a wrong checksum, the GUID can be there by chance
    std::string damaged = headers[0];
    damaged[0x10] ^= 1;
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(volumeWithDataAt100h(guid, damaged))) == U_SUCCESS);
    CHECK(countItems(model, Types::FtwStore) == 0);
    CHECK(hasMessage(parser, "FTW store candidate at offset 100h can't be parsed"));
}

TEST_CASE("The data between the stores of an NVRAM volume is searched for a FIT and Boot Guard manifests")
{
    // The NVRAM volume comes first, and the volume after it, which holds the FIT's address, ends at 4 GB
    const std::string guid(NVRAM_MAIN_STORE_VOLUME_GUID.constData(), 16);
    const std::string keyManifest = keyManifestV2();
    const std::string policy = bootPolicyV2(TCG_HASH_ALGORITHM_ID_SHA256, std::string(32, '\x5A'));
    const size_t policyOffset = 0x100 + ((keyManifest.size() + 0x10) & ~(size_t)7);
    const size_t fitOffset = policyOffset + ((policy.size() + 0x10) & ~(size_t)7);
    const UINT8 types[] = { INTEL_FIT_TYPE_BOOT_GUARD_KEY_MANIFEST, INTEL_FIT_TYPE_BOOT_GUARD_BOOT_POLICY };
    std::vector<std::pair<UINT64, UINT8>> entries;
    entries.push_back(std::make_pair((UINT64)topAddress(0x12000, 0x100), types[0]));
    entries.push_back(std::make_pair((UINT64)topAddress(0x12000, policyOffset), types[1]));
    std::string data = keyManifest;
    data.resize(policyOffset - 0x100, '\xFF');
    data += policy;
    data.resize(fitOffset - 0x100, '\xFF');
    data += fitTable(entries, 0);

    const UByteArray image = toBytes(volumeWithDataAt100h(guid, data)
                                     + topVolume(std::vector<std::string>(), topAddress(0x12000, fitOffset)));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex volume = firstOfSubtype(model, Types::Volume, Subtypes::NvramVolume);
    REQUIRE(volume.isValid());
    REQUIRE(model.rowCount(volume) == 7);
    const UINT8 expected[] = { Types::Padding, Types::BootGuardManifest, Types::Padding, Types::BootGuardManifest,
                               Types::Padding, Types::DirectoryTable,    Types::Padding };
    for (int i = 0; i < 7; i++) {
        CAPTURE(i);
        CHECK(model.type(model.index(i, 0, volume)) == expected[i]);
    }
    const std::vector<std::pair<std::vector<UString>, UModelIndex>> table = parser.getFitTable();
    REQUIRE(table.size() == 3);
    CHECK(table[0].second == model.index(5, 0, volume));
    CHECK(table[1].second == model.index(1, 0, volume));
    CHECK(table[2].second == model.index(3, 0, volume));
    CHECK(ParserInvariants(&model).verify(image).empty());
}

// An NVRAM volume whose header gives it the length and the block map given, with a valid checksum or one off, and
// an FFSv2 volume of 4000h bytes with one file that starts inside that length, at the offset given
static std::string nvramVolumeBeforeFfs(const UINT32 length, const UINT32 blockMapLength, const size_t ffsOffset,
                                        const bool checksumValid)
{
    std::string image =
        volumeWithDataAt100h(std::string(NVRAM_MAIN_STORE_VOLUME_GUID.constData(), 16), std::string());
    image.resize(ffsOffset, '\xFF');
    put(image, 0x20, length, 8);
    put(image, 0x3C, blockMapLength, 4);
    put(image, 0x32, 0, 2);
    UINT16 sum = 0;
    for (size_t i = 0; i < 0x48; i += 2)
        sum = (UINT16)(sum + (UINT8)image[i] + ((UINT8)image[i + 1] << 8));
    put(image, 0x32, (UINT16)(0x10000 - sum + (checksumValid ? 0 : 1)), 2);
    return image + ffsVolume({ ffsFile(0x51, EFI_FV_FILETYPE_RAW, std::string(0x10, 'x')) }, 0x4000);
}

// The sizes of the volumes directly below the image, in order
static std::vector<UINT32> topVolumeSizes(const std::string & bytes, int & files)
{
    const UByteArray image = toBytes(bytes);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    files = countItems(model, Types::File);
    std::vector<UINT32> sizes;
    const UModelIndex root = model.index(0, 0);
    for (int i = 0; i < model.rowCount(root); i++) {
        const UModelIndex index = model.index(i, 0, root);
        if (model.type(index) == Types::Volume)
            sizes.push_back((UINT32)(model.header(index).size() + model.body(index).size()));
    }
    return sizes;
}

TEST_CASE("A volume whose block map ends before the next volume ends there, when its length runs into that one")
{
    int files = 0;
    const std::vector<UINT32> sizes = topVolumeSizes(nvramVolumeBeforeFfs(0x5000, 0x2000, 0x3000, true), files);
    REQUIRE(sizes.size() == 2);
    CHECK(sizes[0] == 0x2000);
    CHECK(sizes[1] == 0x4000);
    CHECK(files == 1);
}

TEST_CASE("A volume with a wrong header checksum ends at the next volume, when its length runs into that one")
{
    int files = 0;
    std::vector<UINT32> sizes = topVolumeSizes(nvramVolumeBeforeFfs(0x5000, 0x5000, 0x3000, false), files);
    REQUIRE(sizes.size() == 2);
    CHECK(sizes[0] == 0x3000);
    CHECK(sizes[1] == 0x4000);
    CHECK(files == 1);

    // So it does when its block map is longer than its length
    sizes = topVolumeSizes(nvramVolumeBeforeFfs(0x5000, 0x6000, 0x3000, false), files);
    REQUIRE(sizes.size() == 2);
    CHECK(sizes[0] == 0x3000);
}

TEST_CASE(
    "A volume keeps its length over the start of another when its header is sound or the other isn't aligned")
{
    int files = 0;
    std::vector<UINT32> sizes = topVolumeSizes(nvramVolumeBeforeFfs(0x5000, 0x5000, 0x3000, true), files);
    REQUIRE(!sizes.empty());
    CHECK(sizes[0] == 0x5000);
    sizes = topVolumeSizes(nvramVolumeBeforeFfs(0x5000, 0x5000, 0x3010, false), files);
    REQUIRE(!sizes.empty());
    CHECK(sizes[0] == 0x5000);
}

TEST_CASE("A volume keeps its length over the start of another that runs past the end of the data")
{
    int files = 0;
    const std::string image = nvramVolumeBeforeFfs(0x5000, 0x2000, 0x3000, true);
    const std::vector<UINT32> sizes = topVolumeSizes(image.substr(0, 0x6000), files);
    REQUIRE(sizes.size() == 1);
    CHECK(sizes[0] == 0x5000);
}

TEST_CASE("A volume of zero file system GUID is an Apple microcode volume only with its layout")
{
    const std::string zero(16, '\0');
    const UByteArray image = toBytes(volumeWithDataAt100h(zero, microcodeUpdate(0x3D0, 0x400)));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(firstOfSubtype(model, Types::Volume, Subtypes::AppleMicrocodeVolume).isValid());
    CHECK(countItems(model, Types::IntelMicrocode) == 1);
    CHECK(ParserInvariants(&model).verify(image).empty());

    // A byte set before 100h, or no update at 100h, leaves the volume unknown
    std::string early = volumeWithDataAt100h(zero, microcodeUpdate(0x3D0, 0x400));
    early[0x80] = 0;
    TreeModel earlyModel;
    FfsParser earlyParser(&earlyModel);
    REQUIRE(earlyParser.parse(toBytes(early)) == U_SUCCESS);
    CHECK(firstOfSubtype(earlyModel, Types::Volume, Subtypes::UnknownVolume).isValid());
    TreeModel dataModel;
    FfsParser dataParser(&dataModel);
    REQUIRE(dataParser.parse(toBytes(volumeWithDataAt100h(zero, std::string(0x40, 'x')))) == U_SUCCESS);
    CHECK(firstOfSubtype(dataModel, Types::Volume, Subtypes::UnknownVolume).isValid());
}

// A volume of HP's file system GUID with the data given right after its header, the rest FFh
static std::string hpVolume(const std::string & data)
{
    std::string volume = volumeWithDataAt100h(std::string(EFI_HP_FILE_SYSTEM_GUID.constData(), 16), std::string());
    volume.replace(0x48, data.size(), data);
    return volume;
}

// An empty VSS2 store of 100h bytes with the signature given
static std::string vss2Store(const UByteArray & signature)
{
    std::string store(0x100, '\xFF');
    store.replace(0, 16, std::string(signature.constData(), 16));
    put(store, 0x10, store.size(), 4);
    store[0x14] = (char)NVRAM_VSS_VARIABLE_STORE_FORMATTED;
    store[0x15] = (char)NVRAM_VSS_VARIABLE_STORE_HEALTHY;
    put(store, 0x16, 0, 6);
    return store;
}

// An authenticated variable of a VSS2 store, without alignment bytes behind it
static std::string vss2Variable(const std::string & name, const std::string & data)
{
    std::string variable("\xAA\x55\x3F\0\7\0\0\0", 8);
    variable += std::string(28, '\0') + std::string(8, '\0') + std::string(16, '\x21');
    put(variable, 36, 2 * name.size() + 2, 4);
    put(variable, 40, data.size(), 4);
    for (size_t i = 0; i < name.size(); i++)
        variable += std::string(1, name[i]) + '\0';
    return variable + std::string(2, '\0') + data;
}

TEST_CASE("An Insyde FDC store outside an NVRAM volume isn't taken for the volume whose header it holds")
{
    // The header is the one of the main NVRAM volume, whose length runs over what follows the store
    const std::string header = nvramVolumeBeforeFfs(0x4000, 0x1000, 0x48, true).substr(0, 0x48);
    const std::string variable = vss2Variable("Setup", "abcde");
    for (int i = 0; i < 4; i++) {
        CAPTURE(i);
        std::string store = std::string("_FDC\0\0\0\0", 8)
            + header
            + std::string("$VSS\xFF\xFF\xFF\xFF\x5A\xFE\0\0\0\0\0\0", 16)
            + variable;
        store.resize(0x200, '\xFF');
        // The second size is larger than the image, the third one leaves no room for the header
        put(store, 4, i == 1 ? 0x100000 : i == 2 ? 0x40 : store.size(), 4);
        if (i == 3)
            store[8 + 0x28] = '-';
        TreeModel model;
        FfsParser parser(&model);
        const UByteArray image =
            toBytes(ffsVolume(std::vector<std::string>())
                    + std::string(0x21, '\x11')
                    + store
                    + std::string(0x10, '\x22')
                    + ffsVolume(std::vector<std::string>(1, ffsFile(0x51, EFI_FV_FILETYPE_RAW, "abc")), 0x1000));
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK(countItems(model, Types::FdcStore) == (i == 0 ? 1 : 0));
        if (i != 0)
            continue;
        const UModelIndex fdc = firstItem(model, Types::FdcStore);
        CHECK(model.fullSize(fdc) == 0x200);
        CHECK(model.headerSize(fdc) == 0x50);
        CHECK(countItems(model, Types::VssEntry) == 1);
        CHECK(str(model.text(firstItem(model, Types::VssEntry))) == "Setup");
        CHECK(countItems(model, Types::Volume) == 2);
        CHECK(countItems(model, Types::File) == 1);
    }
}

// A file of Insyde's store in the flash: a header with the sizes, the name in UTF-16, and the data
static std::string insydeStoredFile(const std::string & name, const std::string & data)
{
    std::string file("FDRS\0\0\0\0\0\0\0\0\x3F\xFF\xFF\xFF", 16);
    for (size_t i = 0; i <= name.size(); i++)
        file += std::string(1, i < name.size() ? name[i] : '\0') + '\0';
    put(file, 4, data.size(), 4);
    put(file, 8, 2 * name.size() + 2, 4);
    return file + data;
}

TEST_CASE("The files of Insyde's store are items, and the hash of the recovery capsule is checked")
{
    const std::string capsule(0x123, 'c');
    std::string hash(32, '\0');
    sha256(capsule.data(), capsule.size(), &hash[0]);
    const std::string backup = ffsVolume(std::vector<std::string>(1, ffsFile(0x51, EFI_FV_FILETYPE_RAW, "abc")));
    struct Case {
        int offset; // Within the file with the hash, of a byte that changes
        int files;
        const char* check;
    };
    const Case cases[] = {
        { -1, 3, "Capsule hash: valid" },
        { 0x30, 3, "Capsule hash: invalid" },
        { 0x08, 2, NULL }, // The size of the name, odd
        { 0x24, 2, NULL }, // The zero that ends the name
        { 0x12, 2, NULL }, // A letter of the name, not printable
        { 0x07, 2, NULL }, // The size of the data, larger than the image
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string hashFile = insydeStoredFile("MeHash.bin", hash);
        if (cases[i].offset >= 0)
            hashFile[cases[i].offset] ^= cases[i].offset == 0x12 ? 0x60 : 0x41;
        TreeModel model;
        FfsParser parser(&model);
        const UByteArray image = toBytes(ffsVolume(std::vector<std::string>())
                                         + std::string(0x20, '\x11')
                                         + hashFile
                                         + std::string(0x40, '\xFF')
                                         + insydeStoredFile("MeRecov.Cap", capsule)
                                         + std::string(0x40, '\xFF')
                                         + insydeStoredFile("BackupSbb.bin", backup)
                                         + std::string(0x40, '\xFF'));
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK(countItems(model, Types::VendorData) == cases[i].files);
        CHECK(hasMessage(parser, "hash of the ME recovery capsule is invalid") == (i == 1));
        // The backup of the BIOS region is searched
        CHECK(countItems(model, Types::File) == 1);
        if (!cases[i].check)
            continue;
        const UModelIndex item = firstItem(model, Types::VendorData);
        CHECK(model.subtype(item) == Subtypes::InsydeVendorData);
        CHECK(str(model.name(item)) == "Insyde stored file");
        CHECK(str(model.text(item)) == "MeHash.bin");
        CHECK(model.headerSize(item) == 0x26);
        CHECK(str(model.info(item)).find("File name: MeHash.bin\nState: FFFFFF3Fh") != std::string::npos);
        CHECK(str(model.info(item)).find(cases[i].check) != std::string::npos);
        const UModelIndex last = model.index(model.rowCount(model.parent(item)) - 2, 0, model.parent(item));
        CHECK(str(model.text(last)) == "BackupSbb.bin");
        CHECK(model.type(model.index(0, 0, last)) == Types::Volume);
    }
}

// HP's backup of the boot block: a marker, the size of the block and a signature in front of the content
static std::string hpBootBlock(const std::string & marker, const std::string & content, const size_t size)
{
    std::string block = marker;
    block.resize(0x10, '\x05');
    put(block, 0x0C, size, 4);
    block += std::string(0x100, '\x5A') + content;
    block.resize(size, '\xFF');
    return block;
}

TEST_CASE("HP's signed backup of the boot block is found with the files or the volume in it")
{
    // The files follow each other without alignment, the first one has 1Bh bytes
    const std::string files =
        ffsFile(0x51, EFI_FV_FILETYPE_FREEFORM, "abc") + ffsFile(0x52, EFI_FV_FILETYPE_FREEFORM, "defgh");
    std::string damaged = files;
    damaged[1] ^= 1;
    const std::string lzma(compressedFixedFile, sizeof(compressedFixedFile) - 1);
    // A section with an area of the flash instead of sections: 20h other bytes, then a volume with a file
    std::string area(5, '\0');
    put(area, 0, 0x220, 4);
    area[4] = EFI_STANDARD_COMPRESSION;
    area += bytesOfHex("590000002002000000384C56D99FF7DBFE529D46852244AED1BB43A573C02D4A03B52B5E0220D1E8572944898E"
                       "4087FB1E2DBC5C390034E5F40CDD5CEA709ABC68BEDBB39F405DCF654C54789028436E7624752179EEB33F2404"
                       "81BB4D1FDF0000");
    const std::string packed = ffsFile(0x53, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_COMPRESSION, area));
    struct Case {
        std::string block;
        bool found;
        int files;
        int volumes;
        int children;
    };
    const Case cases[] = {
        { hpBootBlock("$FVBBSIG", files, 0x1000), true, 2, 1, 3 },
        { hpBootBlock("HP BB BFR OK", files, 0x2000), true, 2, 1, 3 },
        { hpBootBlock("$FVBBSIG", lzma, 0x2000), true, 1, 2, 2 },
        { hpBootBlock("$FVBBSIG", std::string(), 0x1000), true, 0, 1, 0 },
        { hpBootBlock("$FVBBSIG", packed, 0x1000), true, 2, 2, 2 },
        { hpBootBlock("$FVBBSIG", damaged, 0x1000), false, 0, 1, 0 },
        { hpBootBlock("HP BB BFR KO", files, 0x1000), false, 0, 1, 0 },
        { std::string("HP BB BFR OK\xFF\xFF\xFF\xFF", 16) + std::string(0x1000, '\xFF'), false, 0, 1, 0 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        const UByteArray image = toBytes(ffsVolume(std::vector<std::string>())
                                         + std::string(0x20, '\x11')
                                         + cases[i].block
                                         + std::string(0x40, '\x22'));
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK(countItems(model, Types::File) == cases[i].files);
        CHECK(countItems(model, Types::Volume) == cases[i].volumes);
        const UModelIndex item = firstItem(model, Types::VendorData);
        REQUIRE(item.isValid() == cases[i].found);
        if (!cases[i].found)
            continue;
        CHECK(model.subtype(item) == Subtypes::HpVendorData);
        CHECK(str(model.name(item)) == (i == 3 ? "HP boot block signature" : "HP boot block backup"));
        CHECK(model.fullSize(item) == cases[i].block.size());
        CHECK(model.headerSize(item) == 0x110);
        CHECK(model.rowCount(item) == cases[i].children);
        const std::string info = str(model.info(item));
        CHECK((info.find("Marker: $FVBBSIG\nUnknown: 5050505h") != std::string::npos) == (i != 1));
        CHECK((info.find("Marker: HP BB BFR OK") != std::string::npos) == (i == 1));
        CHECK(!hasMessage(parser, "unaligned file"));
        CHECK(hasMessage(parser, "parseSections") == (i < 2));
        // What was packed lies right below the item that held it
        CHECK(countItems(model, Types::VendorData) == 1);
        if (i == 2 || i == 4) {
            const UModelIndex packedItem = i == 2 ? item : model.index(0, 0, model.index(0, 0, item));
            REQUIRE(model.rowCount(packedItem) == 2);
            CHECK(model.type(model.index(0, 0, packedItem)) == Types::Padding);
            CHECK(model.type(model.index(1, 0, packedItem)) == Types::Volume);
        }
    }
}

TEST_CASE("The end of an AMD flash in HP's backup of the boot block shows the directories in it")
{
    // The last 4000h bytes of a 16 MB flash: a PSP directory with the addresses of a file at 2000h and of one in
    // the part that isn't there, and a BIOS directory with the flash offset of a file at 3000h
    std::string area(0x4000, '\xFF');
    std::vector<std::string> pspEntries;
    pspEntries.push_back(pspEntry(AMD_ABL0, 0x100, 0xFFFFE000));
    pspEntries.push_back(pspEntry(AMD_FW_PSP_BOOTLOADER, 0x100, 0xFFFF0000));
    const std::string pspDirectory = amdDirectory(AMD_PSP_DIRECTORY_HEADER_SIGNATURE, pspEntries);
    std::string biosEntry(24, '\0');
    biosEntry[0] = AMD_BIOS_APCB;
    put(biosEntry, 4, 0x200, 4);
    put(biosEntry, 8, 0xFFF000, 4);
    const std::string biosDirectory =
        amdDirectory(AMD_BIOS_HEADER_SIGNATURE, std::vector<std::string>(1, biosEntry), 0x20000000);
    area.replace(0, pspDirectory.size(), pspDirectory);
    area.replace(0x1000, biosDirectory.size(), biosDirectory);
    area.replace(0x2000, 0x100, std::string(0x100, '\x31'));
    area.replace(0x3000, 0x200, std::string(0x200, '\x32'));
    const std::string packed =
        bytesOfHex("5D000001000040000000000000001214066510E6C025AE5E9D78E26B3AA32D76554EEB2737BECB0D07BFC85AF3"
                   "EFD9690B5EB23C3F4A293B281DBCB077D6DE34D2807CF79217127166FD7BEE3682A49A593E89F754AC5CA024F4"
                   "0FD8A80556F26BA7287DFEA3F37AA0B6113180C3C03DB9BC480CD91DF5FC4287DE21021B707B9FFFFF95B4D780");
    const std::string guid(HP_BOOT_BLOCK_BIOS_FILE_GUID.constData(), sizeof(EFI_GUID));
    const std::string file = ffsFileWithGuid(guid, EFI_FV_FILETYPE_FREEFORM, lzmaSection(packed));
    const UByteArray image =
        toBytes(ffsVolume(std::vector<std::string>()) + hpBootBlock("$FVBBSIG", file, 0x1000));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    CHECK(messageCount(parser, "") == 0);

    const UModelIndex flash = firstOfSubtype(model, Types::Image, Subtypes::AmdImage);
    REQUIRE(flash.isValid());
    CHECK(str(model.name(flash)) == "AMD image");
    CHECK(model.body(flash) == toBytes(area));
    CHECK(str(model.info(flash)).find("Flash offset: FFC000h") != std::string::npos);
    const UModelIndex section = model.parent(flash);
    CHECK(model.type(section) == Types::Section);
    CHECK(model.rowCount(section) == 1);

    // Both tables, their files and the paddings between them lie next to each other
    const struct {
        UINT8 type;
        UINT32 offset;
    } expected[] = { { Types::DirectoryTable, 0 }, { Types::Padding, 0x30 },   { Types::DirectoryTable, 0x1000 },
                     { Types::Padding, 0x1028 },   { Types::PspFile, 0x2000 }, { Types::Padding, 0x2100 },
                     { Types::PspFile, 0x3000 },   { Types::Padding, 0x3200 } };
    const int count = (int)(sizeof(expected) / sizeof(expected[0]));
    REQUIRE(model.rowCount(flash) == count);
    for (int i = 0; i < count; i++) {
        CAPTURE(i);
        CHECK(model.type(model.index(i, 0, flash)) == expected[i].type);
        CHECK(model.offset(model.index(i, 0, flash)) == expected[i].offset);
    }
    const UModelIndex table = model.index(0, 0, flash);
    CHECK(str(model.info(model.index(0, 0, table))).find("File location: FFFFE000h, offset: 2000h\n")
          != std::string::npos);
    CHECK(
        str(model.info(model.index(1, 0, table))).find("File location: FFFF0000h, not in this part of the flash\n")
        != std::string::npos);

    // In a dump of a 16 MB flash with some bytes behind it, the copy still begins at the same place of the flash
    std::string dump(0x1000010, '\xFF');
    const std::string pspTable = amdDirectory(AMD_PSP_DIRECTORY_HEADER_SIGNATURE, std::vector<std::string>());
    put(dump, AMD_EMBEDDED_FIRMWARE_OFFSET, AMD_EMBEDDED_FIRMWARE_SIGNATURE, 4);
    put(dump, AMD_EMBEDDED_FIRMWARE_OFFSET + offsetof(AMD_EMBEDDED_FIRMWARE, PSP_Directory), 0xFF021000, 4);
    dump.replace(0x21000, pspTable.size(), pspTable);
    dump.replace(0x100000, image.size(), std::string(image.constData(), image.size()));
    TreeModel dumpModel;
    FfsParser dumpParser(&dumpModel);
    REQUIRE(dumpParser.parse(toBytes(dump)) == U_SUCCESS);
    const UModelIndex dumpFile = firstOfSubtype(dumpModel, Types::File, EFI_FV_FILETYPE_FREEFORM);
    REQUIRE(dumpFile.isValid());
    const UModelIndex dumpFlash = firstOfSubtype(dumpModel, Types::Image, Subtypes::AmdImage, dumpFile);
    REQUIRE(dumpFlash.isValid());
    CHECK(str(dumpModel.info(dumpFlash)).find("Flash offset: FFC000h") != std::string::npos);
}

TEST_CASE("HP's page with the signatures of the main volume is found")
{
    std::string page("$FVMNSIG\0\0\0\0\0\0\0\0", 16);
    page += std::string(0x100, '\x5A');
    std::string second = page + "SECURE_HP_SIGNATURE";
    second.resize(0x131, '\0');
    second += std::string(0x100, '\x5B') + std::string("\0SIG_END", 8);
    page.resize(0x1000, '\xFF');
    second.resize(0x1000, '\xFF');
    std::string other = page;
    other[0x800] = '\0';
    const std::string pages[] = { page, second, other };
    for (int i = 0; i < 3; i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        const UByteArray image = toBytes(ffsVolume(std::vector<std::string>())
                                         + std::string(0x20, '\x11')
                                         + pages[i]
                                         + std::string(0x40, '\x22'));
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const UModelIndex item = firstItem(model, Types::VendorData);
        REQUIRE(item.isValid() == (i != 2));
        if (i == 2)
            continue;
        CHECK(str(model.name(item)) == "HP $FVMNSIG page");
        CHECK(model.fullSize(item) == 0x1000);
        CHECK(str(model.info(item)).find(i == 0 ? "Signatures: 1" : "Signatures: 2") != std::string::npos);
    }
}

// Signatures of the images below, made with the published test key of manifestKeyModulus. Big-endian
static const char hpVolumeSignature[] =
    "90C80AFD7BC2BB4C22136591A3198E205BCF56B45C1BE89DB28B853F13BEB92D35370C73086F1EF7F7605E9C2CC66B1E"
    "310B6262348727A21993B1750C39333715F2212F9D92FDB090ECCDF31AC5CE4D5AA86BB44DFD18060EA2BCC26B979CEF"
    "A22133DC43725CA9739994FDEDED0028DA2F3B644F539E84EBDB634AA4F1A9304D873433C5DBFFE65F0A7ADADDD34429"
    "A82D9B1229910CBF005E7DE24BF2142E5DC681A391BB3C7B94FC5DA453E913FC3700D32C7DA4086B138EAFBF788631FD"
    "A3F00A925BC8BA1D1AA045897D86CFBEC2E53F55A4AED933C9D6BD8EC8AB631CAB6DF39E3D5629E52E6E0DD40B7AFDC1"
    "AF6DD1ACCA85E69D06A8CDE2AD1BDC68";
static const char hpBackupSignature[] =
    "AEFCEF7D5D85BCD689BC2F3321B1D016921244096D9E1354D048523C281185EE679CFE983EF7D45EFBACFC87137DB3FA"
    "377972F0FABAF8CEECD092360ECA52D9AA43E6CBD6BA000B7A09B64FB7F99F885EDC258942657B46C6F67519602DA829"
    "244B03CE99363E34EE67675BD952913B64C2F25202D39C6EB4C9533B9CF253A1C144F5993292A56BF1B8909F1FAA3DEE"
    "89A35099D4BD141FAD4A71E2769141DEE4D5BDF4CD570EED962053A6BF5B4019DBFF53AD1087A84A55958F28367345DF"
    "4E542B1543F68ADD10B1ADA745716A57891CF9CB07F6987B680B90188653DB393E20DB6CDEC4E777126686E79266D6EF"
    "D28BBBFBA766B5470A83FF1F111FF100";
static const char hpBootSignature[] =
    "859DD8AFBE43221FBE02688C9EFFA488DD951F0FCC6BEA6672D3EE4189C16CE6BB8408966133550BF7AE1BAAE3AE5DE5"
    "8906D73E88D391DAB7DE65F4C748A8FCF6AFA9D8FF7A646C6CD62A0066E00DDE126039DDE19335A6948E29F7C8BBFDB2"
    "269C7E4F9CEFAD44E6F88BCCD18E4911819F3E904A80A6B1DFA411F91E0F02E36718CBE4C00FE9F49B3A59DD1096902F"
    "B8E522C9DDE4693996F272F4BE80DE2F669E59631A4E52ACE7CF95EB3684AA47AA5D887D075EE881130A7CBE4D303681"
    "8566F1A47EE5BF347F6DE0A0002EE314E91382B7E92F501975D63347A35F439367BF4C4133E3B65260CE0322E278E42F"
    "E6BD0B55F18ED674CFAEE89EC94E93AC";

static void putHpSignature(std::string & block, const char* hex)
{
    const std::string signature = bytesOfHex(hex);
    block.replace(0x10, signature.size(), std::string(signature.rbegin(), signature.rend()));
}

// A volume with the file of the key at 1000h, the page with the signature of another volume, a block that signs a
// backup or the boot block, that volume and the boot block behind it
static std::string hpSignedImage(const std::string & key, const std::string & block)
{
    std::string page("$FVMNSIG\0\0\0\0\0\0\0\0", 16);
    page.resize(0x110, '\0');
    putHpSignature(page, hpVolumeSignature);
    page += "SECURE_HP_SIGNATURE";
    page.resize(0x131, '\0');
    page += std::string(0x100, '\x5B') + std::string("\0SIG_END", 8);
    page.resize(0x1000, '\xFF');
    const std::string guid(HP_PUBLIC_KEY_FILE_GUID.constData(), HP_PUBLIC_KEY_FILE_GUID.size());
    std::string image(0x6000, '\x77');
    image.replace(0, 0x1000, std::string(0x1000, '\x66'));
    image.replace(0x1000, 0x1000, ffsVolume({ ffsFileWithGuid(guid, EFI_FV_FILETYPE_RAW, key) }, 0x1000));
    image.replace(0x2000, page.size(), page);
    image.replace(0x3000, block.size(), block);
    image.replace(0x4000, 0x1000, ffsVolume(std::vector<std::string>(), 0x1000));
    return image;
}

TEST_CASE("HP's signatures of the main volume, the boot block and its backup are checked")
{
    const std::string files =
        ffsFile(0x51, EFI_FV_FILETYPE_FREEFORM, "abc") + ffsFile(0x52, EFI_FV_FILETYPE_FREEFORM, "defgh");
    std::string backup = hpBootBlock("$FVBBSIG", files, 0x1000);
    putHpSignature(backup, hpBackupSignature);
    std::string single = hpBootBlock("$FVBBSIG", std::string(), 0x1000);
    putHpSignature(single, hpBootSignature);
    std::string unsignedBlock = single;
    unsignedBlock.replace(0x10, 0x100, std::string(0x100, '\0'));
    const char* const volume = "Signature 1: valid\nSigned volume: base 4000h, size 1000h (4096)\n";
    const char* const noVolume = "Signature 1: invalid, no volume has the signed hash\n";
    const char* const noKey = ": not verified, the image doesn't hold the key\n";
    const struct {
        std::string block;
        bool key;
        size_t changed; // Offset of a changed byte, or 0
        const char* page;
        const char* info;
        UINT32 offset; // Of the range that the signature of the block covers, with its size
        UINT32 size;
    } cases[] = {
        { backup, true, 0, volume, "Signature: valid\nSigned data: base 3110h, size 38h (56)\n", 0x3110, 0x38 },
        { backup, true, 0x4800, noVolume, "Signature: valid\n", 0x3110, 0x38 },
        { backup, true, 0x3110 + 0x18, volume, "Signature: invalid\n", 0x3110, 0x38 },
        { single, true, 0, volume, "Signature: valid\nSigned data: base 5000h, size 1000h (4096)\n", 0x5000,
          0x1000 },
        { single, true, 0x5010, volume, "Signature: invalid\n", 0x5000, 0x1000 },
        { single, true, 0x4800, noVolume, "Signature: not verified, the signed data wasn't found\n", 0, 0 },
        { unsignedBlock, true, 0, volume, "Signature: none\n", 0, 0 },
        { backup, false, 0, noKey, noKey, 0, 0 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string bytes = hpSignedImage(
            cases[i].key ? bytesOfHex(manifestKeyModulus) : std::string(0x100, '\x99'), cases[i].block);
        if (cases[i].changed != 0)
            bytes[cases[i].changed] ^= 1;
        const UByteArray image = toBytes(bytes);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const UModelIndex page = model.findByBase(0x2000);
        REQUIRE(str(model.name(page)) == "HP $FVMNSIG page");
        const std::string pageInfo = str(model.info(page));
        CHECK(pageInfo.find(cases[i].page) != std::string::npos);
        CHECK(pageInfo.find("Signature 2: not verified, the signed data isn't known\n") != std::string::npos);
        const bool volumeValid = cases[i].page == volume;
        CHECK(hasMessage(parser, "no volume has the hash that the HP $FVMNSIG page signs")
              == (cases[i].page == noVolume));
        const std::vector<COVERAGE_RECORD> pageCoverage = coverageOf(model, page);
        REQUIRE(pageCoverage.size() == (volumeValid ? 1 : 0));
        if (volumeValid) {
            CHECK(pageCoverage[0].check == CoverageChecks::HpSignature);
            CHECK(pageCoverage[0].offset == 0x4000);
            CHECK(pageCoverage[0].verdict == CoverageVerdicts::Valid);
        }

        const UModelIndex item = model.index(page.row() + 1, 0, model.parent(page));
        const bool isBackup = cases[i].block == backup;
        REQUIRE(str(model.name(item)) == (isBackup ? "HP boot block backup" : "HP boot block signature"));
        CHECK(str(model.info(item)).find(cases[i].info) != std::string::npos);
        const bool failed = std::string(cases[i].info) == "Signature: invalid\n";
        CHECK(hasMessage(parser,
                         isBackup ? "signature of the HP boot block backup is invalid"
                                  : "signature of the HP boot block is invalid")
              == failed);
        const std::vector<COVERAGE_RECORD> coverage = coverageOf(model, item);
        REQUIRE(coverage.size() == (cases[i].size != 0 ? 1 : 0));
        if (cases[i].size != 0) {
            CHECK(coverage[0].offset == cases[i].offset);
            CHECK(coverage[0].size == cases[i].size);
            CHECK(coverage[0].verdict == (failed ? CoverageVerdicts::Invalid : CoverageVerdicts::Valid));
        }
        const std::string security = str(parser.getSecurityInfo());
        CHECK((security.find("HP $FVMNSIG page found at base 2000h\n"
                             "Public key: in the file at base 1048h\n"
                             "RSA signature 1:")
               != std::string::npos)
              == cases[i].key);
    }
}

// An FFSv2 volume of 10800h bytes with the file of compressedFixedFile, in two pieces of Tiano compression
static const char* compressedVolumePieces[] = {
    "9D0000000000010001345454E03B33FEFF9C81D7A8D0A44895DA376874AE7805F5280EFA95AF011068746B8B9131B927"
    "DE35BC5CFC62004A289789CF673D3BBA6BE5C38F6D5DE345596FBF6DD663EF3C591879F96CD96BFBBFAB68BFAD515C47"
    "A95188000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000"
    "0000000000000000000000000000000000001FC000",
    "0D00000000080000000928044BFC75E74700100C00",
};

TEST_CASE("Packed data of Fujitsu is unpacked and searched like other raw data")
{
    struct Case {
        int damage; // Where a bit is changed, or -1
        bool found;
        bool unpacked;
    };
    const Case cases[] = {
        { -1, true, true },     { 0x00, false, false }, // The number of pieces
        { 0x04, false, false },                         // The size of all of them when unpacked
        { 0x08, false, false },                         // The size of the block
        { 0x10, false, false },                         // The size of the first piece
        { 0x20, true, false },                          // Its data
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const std::string first = bytesOfHex(compressedVolumePieces[0]);
        const std::string second = bytesOfHex(compressedVolumePieces[1]);
        std::string block(12, '\0');
        put(block, 0, 2, 4);
        put(block, 4, 0x10800, 4);
        std::string sizes(8, '\0');
        put(sizes, 0, 0x10000, 4);
        put(sizes, 4, first.size(), 4);
        block += sizes + first;
        put(sizes, 0, 0x800, 4);
        put(sizes, 4, second.size(), 4);
        block += sizes + second;
        put(block, 8, block.size(), 4);
        if (cases[i].damage >= 0)
            block[cases[i].damage] ^= 1;
        TreeModel model;
        FfsParser parser(&model);
        const UByteArray image = toBytes(std::string(0x40, '\xFF')
                                         + block
                                         + std::string(0x100, '\xFF')
                                         + ffsVolume(std::vector<std::string>()));
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const UModelIndex item = firstItem(model, Types::VendorData);
        REQUIRE(item.isValid() == cases[i].found);
        CHECK(hasMessage(parser, "Fujitsu packed data can't be unpacked")
              == (cases[i].found && !cases[i].unpacked));
        CHECK(countItems(model, Types::File) == (cases[i].unpacked ? 1 : 0));
        if (!cases[i].found)
            continue;
        CHECK(model.subtype(item) == Subtypes::FujitsuVendorData);
        CHECK(str(model.name(item)) == "Fujitsu packed data");
        CHECK(model.base(item) == 0x40);
        CHECK(model.fullSize(item) == block.size());
        CHECK(str(model.info(item)).find("Number of pieces: 2\nUnpacked size: 10800h (67584)")
              != std::string::npos);
        REQUIRE(model.rowCount(item) == (cases[i].unpacked ? 1 : 0));
        if (!cases[i].unpacked)
            continue;
        CHECK(model.uncompressedData(item).size() == 0x10800);
        CHECK(model.type(model.index(0, 0, item)) == Types::Volume);
    }
}

// A stream of EFI 1.1 compression that holds the data as it is: one block, whose code for every byte is the byte
static std::string efiStream(const std::string & data)
{
    const struct {
        UINT32 bits;
        UINT32 value;
    } start[] = { { 16, (UINT32)data.size() }, // The number of codes in the block
                  { 5, 0 },
                  { 5, 10 },  // All code lengths are 8
                  { 9, 256 }, // The number of codes with a length
                  { 4, 0 },
                  { 4, 0 } }; // No positions
    std::vector<bool> bits;
    for (size_t i = 0; i < sizeof(start) / sizeof(start[0]); i++) {
        for (UINT32 bit = start[i].bits; bit-- > 0;)
            bits.push_back(((start[i].value >> bit) & 1) != 0);
    }
    for (size_t i = 0; i < data.size(); i++) {
        for (UINT32 bit = 8; bit-- > 0;)
            bits.push_back((((UINT8)data[i] >> bit) & 1) != 0);
    }
    std::string stream(8 + bits.size() / 8 + 4, '\0');
    put(stream, 0, stream.size() - 8, 4);
    put(stream, 4, data.size(), 4);
    for (size_t i = 0; i < bits.size(); i++) {
        if (bits[i])
            stream[8 + i / 8] = (char)((UINT8)stream[8 + i / 8] | (0x80 >> (i % 8)));
    }
    return stream;
}

TEST_CASE("Fujitsu's packed data holds a PE32 image, or a padding if nothing is known in it")
{
    const std::string section = pe32Section(0, 0x2022, 0);
    const struct {
        std::string data;
        const char* info;
        UINT8 type;
    } cases[] = {
        { std::string(8, '\0') + "$_IFLASH_INI_IMG" + std::string(0x40, 'i'),
          "Contents: Insyde flash tool settings\nNumber of pieces: 1\nUnpacked size: 58h (88)", Types::Padding },
        { section.substr(sizeof(EFI_COMMON_SECTION_HEADER)), "Number of pieces: 1\nUnpacked size: 148h (328)",
          Types::ExecutableImage },
        { std::string(0x80, 'x'), "Number of pieces: 1\nUnpacked size: 80h (128)", Types::Padding },
        { "MZ" + std::string(0x80, 'x'), "Number of pieces: 1\nUnpacked size: 82h (130)", Types::Padding }
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const std::string stream = efiStream(cases[i].data);
        std::string block(20, '\0');
        put(block, 0, 1, 4);
        put(block, 4, cases[i].data.size(), 4);
        put(block, 8, block.size() + stream.size(), 4);
        put(block, 12, cases[i].data.size(), 4);
        put(block, 16, stream.size(), 4);
        TreeModel model;
        FfsParser parser(&model);
        const UByteArray image = toBytes(std::string(0x40, '\xFF')
                                         + block
                                         + stream
                                         + std::string(0x100, '\xFF')
                                         + ffsVolume(std::vector<std::string>()));
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const UModelIndex item = firstItem(model, Types::VendorData);
        REQUIRE(item.isValid());
        CHECK(model.uncompressedData(item) == toBytes(cases[i].data));
        CHECK(str(model.text(item)) == "");
        CHECK(str(model.info(item)).find(cases[i].info) != std::string::npos);
        CHECK(str(model.info(item)).find("DOS signature") == std::string::npos);
        REQUIRE(model.rowCount(item) == 1);
        const UModelIndex child = model.index(0, 0, item);
        REQUIRE(model.type(child) == cases[i].type);
        CHECK(model.body(child) == toBytes(cases[i].data));
        if (cases[i].type == Types::Padding)
            continue;
        CHECK(str(model.name(child)) == "PE32 image");
        CHECK(model.subtype(child) == Subtypes::Pe32ExecutableImage);
        CHECK(str(model.info(child)).find("\nDOS signature: 5A4Dh\n") != std::string::npos);
    }
}

TEST_CASE("VSS2 stores with default settings are found outside NVRAM volumes")
{
    struct Case {
        int first; // The bytes that change in the first store, and where
        const char* bytes;
        int stores;
    };
    const Case cases[] = {
        { -1, "", 2 },
        { 0x14, "\x5B", 1 }, // Not formatted
        { 0x1C, "\xAB", 1 }, // No variable behind the header
        { 0x12, "\x7F", 1 }, // Larger than the image
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        // The variables of both stores aren't aligned. The first store ends with a block its header has the size
        // of, the second one right behind its last variable
        const std::string guid(NVRAM_VSS2_AUTH_VAR_KEY_DATABASE_GUID.constData(), 16);
        const std::string header = guid + std::string("\0\0\0\0\x5A\xFE\0\0", 8);
        std::string first = header
            + std::string("\x31\0\x0E\0", 4)
            + vss2Variable("Setup", "abcde")
            + vss2Variable("PchSetup", "abc")
            + std::string("$EVS\x0E\0\x31\0\0\0\0\0\0\0", 14);
        std::string second = header + std::string(4, '\0') + vss2Variable("Setup", "abcdef");
        put(first, 16, first.size(), 4);
        put(second, 16, second.size(), 4);
        if (cases[i].first >= 0)
            first.replace(cases[i].first, 1, cases[i].bytes);
        TreeModel model;
        FfsParser parser(&model);
        const UByteArray image = toBytes(ffsVolume(std::vector<std::string>())
                                         + std::string(0x21, '\x11')
                                         + first
                                         + second
                                         + std::string(0x40, '\xFF'));
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK(countItems(model, Types::Vss2Store) == cases[i].stores);
        CHECK(!hasMessage(parser, "VSS2 store"));
        if (i != 0)
            continue;
        CHECK(countItems(model, Types::VssEntry) == 3);
        const UModelIndex store = firstItem(model, Types::Vss2Store);
        REQUIRE(model.rowCount(store) == 2);
        CHECK(str(model.text(model.index(1, 0, store))) == "PchSetup");
        CHECK(model.tailSize(store) == 14);
        CHECK(str(model.info(store)).find("\nTrailer: $EVS\nTrailer data: 3100000000000000") != std::string::npos);
    }
}

TEST_CASE("Variables of a VSS2 store are aligned when nothing follows them directly")
{
    // The monotonic counter of the second variable was never written
    const std::string second = vss2Variable("Boot", "abc").replace(8, 8, std::string(8, '\xFF'));
    const std::string guid(NVRAM_VSS2_AUTH_VAR_KEY_DATABASE_GUID.constData(), 16);
    std::string store = guid
        + std::string("\0\0\0\0\x5A\xFE\0\0\0\0\0\0", 12)
        + vss2Variable("Setup", "abcdef")
        + std::string(2, '\xFF')
        + second
        + std::string(0x41, '\xFF');
    put(store, 16, store.size(), 4);
    TreeModel model;
    FfsParser parser(&model);
    const UByteArray image = toBytes(hpVolume(store));
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    CHECK(countItems(model, Types::VssEntry) == 2);
    const UModelIndex index = firstItem(model, Types::Vss2Store);
    REQUIRE(model.rowCount(index) == 3);
    CHECK(model.alignmentBytes(model.index(0, 0, index)).size() == 2);
    CHECK(model.alignmentBytes(model.index(1, 0, index)).size() == 3);
    CHECK(model.type(model.index(2, 0, index)) == Types::FreeSpace);
}

TEST_CASE("A volume of HP's file system GUID with a VSS2 store after its header is an NVRAM volume")
{
    const UByteArray image = toBytes(hpVolume(vss2Store(NVRAM_VSS2_AUTH_VAR_KEY_DATABASE_GUID)));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(firstOfSubtype(model, Types::Volume, Subtypes::NvramVolume).isValid());
    CHECK(countItems(model, Types::Vss2Store) == 1);
    CHECK(countItems(model, Types::File) == 0);
    CHECK(ParserInvariants(&model).verify(image).empty());

    // Files after the header keep it an FFSv2 volume
    const UByteArray files = toBytes(hpVolume(ffsFile(0x51, EFI_FV_FILETYPE_RAW, std::string(0x10, 'x'))));
    TreeModel filesModel;
    FfsParser filesParser(&filesModel);
    REQUIRE(filesParser.parse(files) == U_SUCCESS);
    CHECK(firstOfSubtype(filesModel, Types::Volume, Subtypes::Ffs2Volume).isValid());
    CHECK(countItems(filesModel, Types::File) == 1);
    CHECK(countItems(filesModel, Types::Vss2Store) == 0);
}

// An ME region file of 2000h bytes: the ROM bypass vector given, then a partition table of one code partition,
// FTPR at 1000h and 1000h long, with a header of the length given and a checksum making its bytes add up to 0
static std::string meRegionFile(const std::string & vector, const UINT8 headerLength)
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

static UINT8 rootSubtype(const std::string & file)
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

TEST_CASE("An ME region or update file is parsed as an ME region")
{
    // Update images keep their partition table after 16 FFh bytes or zeros, with any checksum, and region
    // extracts and update images after ROM bypass code, with a header checksum that holds
    CHECK(rootSubtype(meRegionFile(std::string(0x10, '\xFF'), 0x20)) == Subtypes::MeRegion);
    CHECK(rootSubtype(meRegionFile(std::string(0x10, '\0'), 0x20)) == Subtypes::MeRegion);
    std::string unsummed = meRegionFile(std::string(0x10, '\xFF'), 0x20);
    unsummed[0x1B]++;
    CHECK(rootSubtype(unsummed) == Subtypes::MeRegion);
    const std::string code("\x20\x20\x80\x0F\x40\x00\x00\x10\x00\x00\x00\x00\x00\x00\x00\x00", 0x10);
    CHECK(rootSubtype(meRegionFile(code, 0x30)) == Subtypes::MeRegion);
    CHECK(rootSubtype(meRegionFile(std::string("\xE9\xEB\x0F\x02", 4) + std::string(0xC, '\0'), 0x20))
          == Subtypes::MeRegion);

    // Other bytes before the table are no ROM bypass vector the file is known to have
    std::string uncovered = meRegionFile(code, 0x30);
    uncovered[0x1B]++;
    CHECK(rootSubtype(uncovered) == Subtypes::UefiImage);
    std::string unsummedHeader = meRegionFile(code, 0x20);
    unsummedHeader[0x1B]++;
    CHECK(rootSubtype(unsummedHeader) == Subtypes::UefiImage);
    CHECK(rootSubtype(meRegionFile(std::string(0x10, '\xFF'), 0x20).substr(0x10)) == Subtypes::UefiImage);
}

// The manifest an ME 6 or 7 code partition starts with: the header, version 6.2.50.1062, the partition name and
// 8 bytes, no module entries, then the extensions given, with the manifest's size covering them
static std::string meManifest(const std::string & name, const std::string & extensions)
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
static std::string udcEntry(const std::string & name, const UINT32 offset, const std::string & partition)
{
    std::string entry(0x44, '\0');
    entry.replace(0, 4, "$UDC");
    put(entry, 0x04, 0x44 / 4, 4);
    entry.replace(0x08, 4, name);
    UINT8 digest[32];
    sha256(partition.data(), (unsigned long)partition.size(), digest);
    for (size_t i = 0; i < 32; i++)
        entry[0x0C + i] = (char)digest[31 - i];
    entry.replace(0x2C, 4, name);
    put(entry, 0x3C, offset, 4);
    put(entry, 0x40, partition.size(), 4);
    return entry;
}

// An update partition's entry giving the glue partition's place from the entry, or offset and size 0 for none
static std::string gltExtension(const UINT32 offset, const UINT32 size)
{
    std::string extension(0x10, '\0');
    extension.replace(0, 4, "$GLT");
    put(extension, 0x04, 0x10 / 4, 4);
    put(extension, 0x08, offset, 4);
    put(extension, 0x0C, size, 4);
    return extension;
}

static std::string mcpExtension(const UINT32 codeSize, const UINT32 manifestSize)
{
    std::string extension(0x38, '\0');
    extension.replace(0, 4, "$MCP");
    put(extension, 0x04, 0x38 / 4, 4);
    put(extension, 0x08, codeSize, 4);
    put(extension, 0x0C, manifestSize, 4);
    return extension;
}

static std::string padTo(std::string data, const size_t size, const char fill)
{
    data.resize(size, fill);
    return data;
}

// An ME 6 update image: the update partition at 0, whose entries name FTPR at 1000h and NFTP at 2000h, and
// with glue, an 800h-byte GLUT partition at 3000h
static std::string me6UpdateImage(const bool glue = false)
{
    const std::string ftpr = padTo(meManifest("FTPR", std::string()), 0x1000, 'f');
    const std::string nftp = padTo(meManifest("NFTP", std::string()), 0x1000, 'n');
    const std::string updp = meManifest("UPDP",
                                        udcEntry("FTPR", 0x1000 - 0x290, ftpr)
                                            + udcEntry("NFTP", 0x2000 - 0x2D4, nftp)
                                            + (glue ? gltExtension(0x3000 - 0x318, 0x800) : gltExtension(0, 0)));
    return padTo(updp, 0x1000, '\0') + ftpr + nftp + (glue ? padTo("GLUT", 0x800, 'g') : std::string());
}

static std::vector<UModelIndex> childrenOf(const TreeModel & model, const UModelIndex & index)
{
    std::vector<UModelIndex> children;
    for (int i = 0; i < model.rowCount(index); i++)
        children.push_back(model.index(i, 0, index));
    return children;
}

TEST_CASE("An ME 6 update image holds the partitions its update partition names, with their hashes checked")
{
    const UByteArray image = toBytes(me6UpdateImage());
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex root = model.index(0, 0);
    CHECK(model.type(root) == Types::Image);
    CHECK(model.subtype(root) == Subtypes::MeUpdateImage);
    CHECK(str(model.info(root)).find("Version: 6.2.50.1062") != std::string::npos);
    const std::vector<UModelIndex> partitions = childrenOf(model, root);
    REQUIRE(partitions.size() == 3);
    const char* names[] = { "UPDP", "FTPR", "NFTP" };
    for (size_t i = 0; i < 3; i++) {
        CHECK(model.type(partitions[i]) == Types::MePartition);
        CHECK(model.subtype(partitions[i]) == Subtypes::CodeFptPartition);
        CHECK(str(model.name(partitions[i])) == names[i]);
        CHECK(model.offset(partitions[i]) == i * 0x1000);
        CHECK(model.fullSize(partitions[i]) == 0x1000);
    }
    CHECK(str(model.info(partitions[1])).find(", valid") != std::string::npos);
    CHECK(ParserInvariants(&model).verify(image).empty());

    // A partition whose bytes changed says so
    std::string changed = me6UpdateImage();
    changed[0x2F00] = 'x';
    TreeModel changedModel;
    FfsParser changedParser(&changedModel);
    REQUIRE(changedParser.parse(toBytes(changed)) == U_SUCCESS);
    CHECK(str(changedModel.info(childrenOf(changedModel, changedModel.index(0, 0))[2])).find(", invalid")
          != std::string::npos);
    CHECK(hasMessage(changedParser, "NFTP partition hash is invalid"));
}

TEST_CASE("An ME 6 update image holds the glue partition its update partition places")
{
    const UByteArray image = toBytes(me6UpdateImage(true));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const std::vector<UModelIndex> partitions = childrenOf(model, model.index(0, 0));
    REQUIRE(partitions.size() == 4);
    CHECK(model.type(partitions[3]) == Types::MePartition);
    CHECK(model.subtype(partitions[3]) == Subtypes::GlutFptPartition);
    CHECK(str(model.name(partitions[3])) == "GLUT");
    CHECK(model.offset(partitions[3]) == 0x3000);
    CHECK(model.fullSize(partitions[3]) == 0x800);
    CHECK(ParserInvariants(&model).verify(image).empty());

    // A glue partition past the end of the image is no ME update image
    TreeModel cutModel;
    FfsParser cutParser(&cutModel);
    (void)cutParser.parse(toBytes(me6UpdateImage(true).substr(0, 0x3400)));
    CHECK(cutModel.subtype(cutModel.index(0, 0)) == Subtypes::UefiImage);
}

TEST_CASE("An ME 7 update image holds its partitions by the code sizes of their manifests")
{
    // FTPR's code ends at 1800h, and NFTP starts at the next 1000h boundary, after FFh bytes. The code size leaves
    // out the manifest in front of the code
    const std::string ftprManifest = meManifest("FTPR", mcpExtension(0x1800 - 0x2C8, 0x2C8));
    const std::string nftpManifest = meManifest("NFTP", mcpExtension(0x1000 - 0x2C8, 0x2C8));
    const UByteArray image =
        toBytes(padTo(padTo(ftprManifest, 0x1800, 'f'), 0x2000, '\xFF') + padTo(nftpManifest, 0x1000, 'n'));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex root = model.index(0, 0);
    CHECK(model.subtype(root) == Subtypes::MeUpdateImage);
    const std::vector<UModelIndex> children = childrenOf(model, root);
    REQUIRE(children.size() == 3);
    CHECK(str(model.name(children[0])) == "FTPR");
    CHECK(model.fullSize(children[0]) == 0x1800);
    CHECK(model.type(children[1]) == Types::Padding);
    CHECK(str(model.name(children[2])) == "NFTP");
    CHECK(model.offset(children[2]) == 0x2000);
    CHECK(model.fullSize(children[2]) == 0x1000);
    CHECK(str(model.info(children[0])).find("Code size: 1538h (5432)") != std::string::npos);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("A manifest whose partitions can't be found is no ME update image")
{
    // An entry leading to bytes without a manifest, and a code partition without a code size
    std::string image = me6UpdateImage();
    image.replace(0x2000 + 0x1C, 4, "$XXX");
    CHECK(rootSubtype(image) == Subtypes::UefiImage);
    CHECK(rootSubtype(padTo(meManifest("FTPR", std::string()), 0x2000, 'f')) == Subtypes::UefiImage);
}

// A file holding one CSE partition: a version 2 CPD named TEST with one entry of 100h bytes at 40h, then FFh
static std::string cpdFile(const UINT8 headerVersion, const UINT32 entries)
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

TEST_CASE("A file holding one CSE partition is an ME partition named as its CPD")
{
    const UByteArray image = toBytes(cpdFile(2, 1));
    TreeModel model;
    FfsParser parser(&model);
    (void)parser.parse(image);
    const UModelIndex root = model.index(0, 0);
    CHECK(model.type(root) == Types::MePartition);
    CHECK(model.subtype(root) == Subtypes::CodeFptPartition);
    CHECK(str(model.name(root)) == "TEST");
    CHECK(model.fullSize(root) == 0x1000);
    REQUIRE(model.rowCount(root) > 0);
    CHECK(model.type(model.index(0, 0, root)) == Types::CpdStore);
    CHECK(ParserInvariants(&model).verify(image).empty());

    // A table of another version, or one running past the end of the file, is no CPD
    CHECK(rootSubtype(cpdFile(3, 1)) == Subtypes::UefiImage);
    CHECK(rootSubtype(cpdFile(2, 0x1000)) == Subtypes::UefiImage);
}

// A code partition of the size given, as a CPD with the header version given and a manifest only, whose extension
// of the type given holds partitionLength, after an extension of another type
static std::string codePartition(const char* name, const UINT8 headerVersion, const UINT32 extensionType,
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
static std::string meUpdateFileWith(const std::string & unlisted)
{
    std::string file = meRegionFile(std::string(0x10, '\xFF'), 0x20);
    put(file, 0x3C, 0xF40, 4);
    return file.substr(0, 0x1F40) + unlisted;
}

// The name, offset and size of each item in an ME region file's root
static std::vector<std::string> regionItems(const std::string & file, TreeModel & model)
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

TEST_CASE("Code partitions behind the last one of an ME partition table are found by their manifests")
{
    // Each is as long as its manifest says, in either of two extensions, and the next one starts at the next
    // 1000h boundary counted from the first
    const std::string file = meUpdateFileWith(
        padTo(codePartition("LOCL", 1, CPD_EXT_TYPE_PARTITION_INFO, 0x1234, 0x1234), 0x2000, '\xFF')
        + codePartition("WCOD", 2, CPD_EXT_TYPE_IFWI_PARTITION_MANIFEST, 0x1000, 0x1000)
        + std::string(0x100, '\xFF'));
    TreeModel model;
    const std::vector<std::string> items = regionItems(file, model);
    REQUIRE(items.size() == 7);
    CHECK(items[2] == "FTPR 1000h F40h");
    CHECK(items[3] == "LOCL 1F40h 1234h");
    CHECK(items[4] == "Padding 3174h DCCh");
    CHECK(items[5] == "WCOD 3F40h 1000h");
    CHECK(items[6] == "Padding 4F40h 100h");

    // They are code partitions like the listed ones, and their info says that no entry leads to them
    const UModelIndex root = model.index(0, 0);
    const UModelIndex locl = model.index(3, 0, root);
    CHECK(model.type(locl) == Types::FptPartition);
    CHECK(model.subtype(locl) == Subtypes::CodeFptPartition);
    CHECK(str(model.info(locl)).find("FPT entry: absent") != std::string::npos);
    CHECK(str(model.info(model.index(2, 0, root))).find("FPT entry: absent") == std::string::npos);
    REQUIRE(model.rowCount(locl) > 0);
    CHECK(model.type(model.index(0, 0, locl)) == Types::CpdStore);
    CHECK(countItems(model, Types::CpdPartition) == 2);
}

TEST_CASE("The instance ID of a LOCL or WCOD partition is its Text, from either extension of its manifest")
{
    const size_t extension = 0x40 + sizeof(CPD_MANIFEST_HEADER) + 0x10;
    std::string locl = codePartition("LOCL", 1, CPD_EXT_TYPE_PARTITION_INFO, 0x1000, 0x1000);
    put(locl, extension + offsetof(CPD_EXT_PARTITION_INFO, InstanceId), 0x1B, 4);
    std::string wcod = codePartition("WCOD", 2, CPD_EXT_TYPE_IFWI_PARTITION_MANIFEST, 0x1000, 0x1000);
    put(wcod, extension + offsetof(CPD_EXT_IFWI_PARTITION_MANIFEST, InstanceId), 0x2723, 4);
    // Other partitions have an ID too, which tells nothing
    std::string pchc = codePartition("PCHC", 2, CPD_EXT_TYPE_IFWI_PARTITION_MANIFEST, 0x1000, 0x1000);
    put(pchc, extension + offsetof(CPD_EXT_IFWI_PARTITION_MANIFEST, InstanceId), 1, 4);
    TreeModel model;
    const std::vector<std::string> items = regionItems(meUpdateFileWith(locl + wcod + pchc), model);
    REQUIRE(items.size() == 6);
    const struct {
        const char* name;
        const char* text;
        const char* line;
    } cases[] = {
        { "LOCL", "Instance 1Bh", "\nInstance ID: 1Bh" },
        { "WCOD", "Instance 2723h", "\nInstance ID: 2723h" },
        { "PCHC", "", "" },
    };
    for (int i = 0; i < 3; i++) {
        CAPTURE(i);
        const UModelIndex partition = model.index(3 + i, 0, model.index(0, 0));
        CHECK(str(model.name(partition)) == cases[i].name);
        CHECK(str(model.text(partition)) == cases[i].text);
        CHECK(str(model.info(partition)).find(cases[i].line) != std::string::npos);
        CHECK((str(model.info(partition)).find("Instance ID: ") == std::string::npos) == (i == 2));
    }
}

TEST_CASE(
    "Older code partitions behind the last one of an ME partition table take the size of their listed namesake")
{
    // The table lists FTPR with 1000h bytes, so each partition behind it with that name takes as much. One with a
    // name the table doesn't list has no size, and what follows it stays padding
    const std::string ftpr = padTo(meManifest("FTPR", std::string()), 0x1000, 'f');
    std::string file = meRegionFile(std::string(0x10, '\xFF'), 0x20);
    file += ftpr + ftpr + padTo(meManifest("LOCL", std::string()), 0x1000, 'l');
    TreeModel model;
    const std::vector<std::string> items = regionItems(file, model);
    REQUIRE(items.size() == 6);
    CHECK(items[2] == "FTPR 1000h 1000h");
    CHECK(items[3] == "FTPR 2000h 1000h");
    CHECK(items[4] == "FTPR 3000h 1000h");
    CHECK(items[5] == "Padding 4000h 1000h");
    CHECK(str(model.info(model.index(4, 0, model.index(0, 0)))).find("FPT entry: absent") != std::string::npos);

    // A partition that would run past the end of the file stays padding too
    TreeModel cutModel;
    const std::vector<std::string> cut = regionItems(file.substr(0, 0x2800), cutModel);
    REQUIRE(cut.size() == 4);
    CHECK(cut[3] == "Padding 2000h 800h");
}

TEST_CASE("An ME region without a version in FTPR and RBEP takes the one of its CODE partition")
{
    std::string file = meRegionFile(std::string(0x10, '\xFF'), 0x20);
    file.replace(0x30, 4, "CODE");
    file.replace(0x1000, 0x290, meManifest("CODE", std::string()));
    file.replace(0x101C, 4, "$MAN");
    TreeModel model;
    (void)regionItems(file, model);
    CHECK(str(model.info(model.index(0, 0))).find("Version: 6.2.50.1062") != std::string::npos);
}

// A BPDT with one entry, for a code partition of the size given at 1000h
static std::string bpdtPartition(const std::string & partition)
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

TEST_CASE("A code partition of an ME partition table that starts with a BPDT shows the partitions of that table")
{
    const std::string code = codePartition("NFTP", 2, CPD_EXT_TYPE_PARTITION_INFO, 0x1000, 0x1000);
    std::string file = meRegionFile(std::string(0x10, '\xFF'), 0x20).substr(0, 0x1000) + bpdtPartition(code);
    file.replace(0x30, 4, "EPP1");
    put(file, 0x3C, 0x2000, 4);
    TreeModel model;
    const std::vector<std::string> items = regionItems(file, model);
    REQUIRE(items.size() == 3);
    CHECK(items[2] == "EPP1 1000h 2000h");
    const UModelIndex epp = model.index(2, 0, model.index(0, 0));
    REQUIRE(model.rowCount(epp) == 3);
    CHECK(model.type(model.index(0, 0, epp)) == Types::BpdtStore);
    CHECK(model.type(model.index(1, 0, epp)) == Types::Padding);
    CHECK(model.type(model.index(2, 0, epp)) == Types::BpdtPartition);
    CHECK(countItems(model, Types::CpdStore) == 1);

    // Only a code partition is searched for one, and only a header of a known version is taken
    std::string data = file;
    data[0x30 + 0x1C] = 1;
    TreeModel dataModel;
    (void)regionItems(data, dataModel);
    CHECK(countItems(dataModel, Types::BpdtStore) == 0);
    std::string version = file;
    version[0x1006] = 3;
    TreeModel versionModel;
    (void)regionItems(version, versionModel);
    CHECK(countItems(versionModel, Types::BpdtStore) == 0);
}

TEST_CASE("The instance ID of a PCOD or DCOD partition of a BPDT is its Text, others repeat their name there")
{
    const struct {
        UINT32 type;
        const char* code;
        const char* name;
        const char* text;
    } cases[] = {
        { BPDT_ENTRY_TYPE_PCOD, "PCOD", "PCOD", "Instance 8102h" },
        { BPDT_ENTRY_TYPE_DCOD, "DCOD", "DCOD", "Instance 8102h" },
        { BPDT_ENTRY_TYPE_NFTP, "NFTP", "Main", "Main" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string code = codePartition(cases[i].code, 2, CPD_EXT_TYPE_IFWI_PARTITION_MANIFEST, 0x1000, 0x1000);
        put(code,
            0x40 + sizeof(CPD_MANIFEST_HEADER) + 0x10 + offsetof(CPD_EXT_IFWI_PARTITION_MANIFEST, InstanceId),
            0x8102, 4);
        std::string file = meRegionFile(std::string(0x10, '\xFF'), 0x20).substr(0, 0x1000) + bpdtPartition(code);
        file.replace(0x30, 4, "EPP1");
        put(file, 0x3C, 0x2000, 4);
        put(file, 0x1018, cases[i].type, 4);
        TreeModel model;
        REQUIRE(regionItems(file, model).size() == 3);
        const UModelIndex epp = model.index(2, 0, model.index(0, 0));
        REQUIRE(model.rowCount(epp) == 3);
        const UModelIndex partition = model.index(2, 0, epp);
        CHECK(str(model.name(partition)) == cases[i].name);
        CHECK(str(model.text(partition)) == cases[i].text);
        CHECK((str(model.info(partition)).find("\nInstance ID: 8102h") != std::string::npos) == (i < 2));
    }
}

TEST_CASE("A partition table whose tool version was never written says so")
{
    const UINT8 headerVersions[] = { 0x20, FPT_HEADER_VERSION_21 };
    for (int i = 0; i < 4; i++) {
        CAPTURE(i);
        std::string file = meRegionFile(std::string(0x10, '\xFF'), 0x20);
        file[0x10 + offsetof(FPT_HEADER, HeaderVersion)] = (char)headerVersions[i / 2];
        const size_t version = 0x10 + offsetof(FPT_HEADER, FitcMajor);
        file.replace(version, 8, std::string("\x0F\0\0\0\x0A\0\xA7\x05", 8));
        // One number of FFFFh alone is a value like any other
        file.replace(version, i % 2 == 0 ? 8 : 2, std::string(i % 2 == 0 ? 8 : 2, '\xFF'));
        TreeModel model;
        (void)regionItems(file, model);
        const std::string info = str(model.info(firstItem(model, Types::FptStore)));
        CHECK(info.find(i % 2 == 0 ? "\nFITC version: not set, all FFh\n" : "\nFITC version: 65535.0.10.1447\n")
              != std::string::npos);
    }
}

TEST_CASE("The backup of an ME partition table in a partition of its own is shown as a table")
{
    // FTPR becomes the partition FPTB, which holds a copy of the table without the 16 bytes in front of it
    std::string file = meRegionFile(std::string(0x10, '\xFF'), 0x20);
    file.replace(0x30, 4, "FPTB");
    file[0x30 + 0x1C] = 1;
    file.replace(0x1000, 0x1000, std::string(0x1000, '\xFF'));
    const std::string plain = file;
    file.replace(0x1000, 0x40, file.substr(0x10, 0x40));
    for (int i = 0; i < 2; i++) {
        CAPTURE(i);
        // The second time the copy names another partition. It still is a table, and no partition comes from it
        if (i == 1)
            file.replace(0x1020, 4, "OTHR");
        TreeModel model;
        const std::vector<std::string> items = regionItems(file, model);
        REQUIRE(items.size() == 3);
        const UModelIndex partition = model.index(2, 0, model.index(0, 0));
        REQUIRE(model.rowCount(partition) == 2);
        const UModelIndex backup = model.index(0, 0, partition);
        CHECK(model.type(backup) == Types::FptStore);
        CHECK(model.fullSize(backup) == 0x40);
        CHECK(str(itemSubtypeToUString(Types::FptStore, model.subtype(backup))) == "Backup");
        CHECK(str(model.text(backup)) == "");
        CHECK(model.rowCount(backup) == 1);
        const std::string info = str(model.info(backup));
        CHECK((info.find("Matches the primary table: yes") != std::string::npos) == (i == 0));
        CHECK((info.find("Matches the primary table: no") != std::string::npos) == (i == 1));
        CHECK(model.type(model.index(1, 0, partition)) == Types::Padding);
        CHECK(countItems(model, Types::FptPartition) == 1);
        const UModelIndex primary = model.index(0, 0, model.index(0, 0));
        CHECK(str(itemSubtypeToUString(Types::FptStore, model.subtype(primary))) == "Primary");
        CHECK(str(model.text(primary)) == "");
    }

    // An erased one stays as it is
    TreeModel plainModel;
    (void)regionItems(plain, plainModel);
    CHECK(countItems(plainModel, Types::FptStore) == 1);
}

// An Intel image whose ME region at 1000h is an IFWI 1.7 layout with the flags given. Its data partition starts
// with a partition table of two entries, FTPR at 2000h and RSTR behind the table, and has a copy of the table
// 1000h behind it when asked for
static std::string ifwi17Image(const UINT8 flags, const bool copy)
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

TEST_CASE("The second partition table of an IFWI 1.7 layout with the redundancy flag is shown as a backup")
{
    const struct {
        UINT8 flags;
        bool copy;
        size_t tables;
    } cases[] = { { 1, true, 2 }, { 0, true, 1 }, { 1, false, 1 } };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = toBytes(ifwi17Image(cases[i].flags, cases[i].copy));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK(countItems(model, Types::FptStore) == cases[i].tables);
        CHECK(countItems(model, Types::FptPartition) == 2);
        // The copy at 2000h of the layout lies between two paddings, and its entries lead to no more partitions
        const UModelIndex dataPartition = model.parent(firstItem(model, Types::FptStore));
        REQUIRE(model.rowCount(dataPartition) == (cases[i].tables == 2 ? 8 : 6));
        const UModelIndex copy = model.index(4, 0, dataPartition);
        CHECK((model.type(copy) == Types::FptStore) == (cases[i].tables == 2));
        if (cases[i].tables == 2) {
            CHECK(model.base(copy) == 0x3000);
            CHECK(str(itemSubtypeToUString(Types::FptStore, model.subtype(copy))) == "Backup");
            CHECK(str(model.info(copy)).find("Matches the primary table: yes") != std::string::npos);
        }
    }
}

TEST_CASE("Bytes behind the last partition of an ME partition table without a size that fits stay padding")
{
    // A partition running past the end of the file, one whose manifest gives no size, and one shorter than its
    // own manifest. What was found before such a partition stays
    const std::string tooLong = codePartition("LOCL", 2, CPD_EXT_TYPE_PARTITION_INFO, 0x1001, 0x1000);
    const std::string unsized = codePartition("LOCL", 2, CPD_EXT_TYPE_USER_INFO, 0x1000, 0x1000);
    const std::string tooShort = codePartition("LOCL", 2, CPD_EXT_TYPE_PARTITION_INFO, 0x80, 0x1000);
    const std::string found = codePartition("WCOD", 2, CPD_EXT_TYPE_PARTITION_INFO, 0x1000, 0x1000);
    const std::string unfit[] = { tooLong, unsized, tooShort };
    for (size_t i = 0; i < 3; i++) {
        TreeModel model;
        const std::vector<std::string> items = regionItems(meUpdateFileWith(unfit[i]), model);
        REQUIRE(items.size() == 4);
        CHECK(items[3] == "Padding 1F40h 1000h");
        TreeModel secondModel;
        const std::vector<std::string> second = regionItems(meUpdateFileWith(found + unfit[i]), secondModel);
        REQUIRE(second.size() == 5);
        CHECK(second[3] == "WCOD 1F40h 1000h");
        CHECK(second[4] == "Padding 2F40h 1000h");
    }
}

// A CSE module in its LZMA layout, 13 bytes of LZMA header and three zero bytes before the stream, and the 300h
// bytes it unpacks to: 32 numbered lines, then zeros
static const char compressedCseModule[] =
    "\x36\x00\x00\x01\x00\x00\x03\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x21\x94\xC5\x04\x68\x1A\xD6"
    "\x47\x5B\x4A\x1D\x43\x0E\xFA\x10\x46\xD8\xDF\x6E\x33\x32\x83\x3C\x9F\xC4\xDE\xF0\x21\x5A\xDE\x03"
    "\x12\x15\xE1\x93\xD6\xF3\x04\xE6\xCB\x70\x39\xA8\x70\xAC\x80\x1F\xF7\xB4\xBE\x8C\xD8\xD2\xD5\xCC"
    "\x46\x79\x24\x8F\x7A\xB3\x67\x3C\xD9\xFB\x24\xBA\x28\xD5\x58\x84\xAB\x3E\xE5\xCD\x37\xE6\xA6\xE6"
    "\xC4\x73\x8A\xA5\x47\x2A\x2C\x77\x99\x7E\x53\xD4\x91\xFE\x11\x9F\xFF\xF3\x45\x9C\x00";

static std::string cseModule()
{
    return std::string(compressedCseModule, sizeof(compressedCseModule) - 1);
}

static std::string unpackedCseModule()
{
    std::string data;
    for (UINT32 i = 0; i < 32; i++)
        data += str(usprintf("CSE module line %02u\n", i));
    return padTo(data, 0x300, '\0');
}

// A digest of the size given, in the reversed byte order module metadata keeps it in
static std::string reversedDigest(const std::string & data, const size_t size)
{
    UINT8 digest[SHA384_HASH_SIZE];
    if (size == SHA256_HASH_SIZE)
        sha256(data.data(), (unsigned long)data.size(), digest);
    else
        sha384(data.data(), (unsigned long)data.size(), digest);
    const std::string ordered(reinterpret_cast<const char*>(digest), size);
    return std::string(ordered.rbegin(), ordered.rend());
}

// A file holding one CSE partition of a manifest, the metadata of a module and the module itself at 200h. The
// metadata holds the module attributes given, with an uncompressed size of 300h
static std::string cseModuleFile(const std::string & module, const UINT8 compression, const UINT8 encryption,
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
static UModelIndex parseCseModule(const std::string & file, TreeModel & model, std::vector<std::string> & messages)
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

TEST_CASE("An LZMA module of a CSE partition holds its unpacked data")
{
    // The image hash covers the module's packed or its unpacked data, and only the digests tell which
    const std::string packed = cseModule();
    const std::string unpacked = unpackedCseModule();
    const struct {
        std::string hash;
        const char* verdict;
    } cases[] = { { reversedDigest(unpacked, SHA384_HASH_SIZE), ", valid for the uncompressed data" },
                  { reversedDigest(unpacked, SHA256_HASH_SIZE), ", valid for the uncompressed data" },
                  { reversedDigest(packed, SHA256_HASH_SIZE), ", valid for the compressed data" } };
    for (size_t i = 0; i < 3; i++) {
        TreeModel model;
        std::vector<std::string> messages;
        const UModelIndex module = parseCseModule(
            cseModuleFile(packed, CPD_EXT_MODULE_COMPRESSION_TYPE_LZMA, 0, cases[i].hash), model, messages);
        REQUIRE(module.isValid());
        CHECK(messages.empty());
        CHECK(model.body(module) == toBytes(packed));
        const std::string info = str(model.info(module));
        CHECK(info.find(str(usprintf("Compression algorithm: LZMA\nLZMA dictionary size: 10000h\n"
                                     "Uncompressed size: %Xh (%u)",
                                     (UINT32)unpacked.size(), (UINT32)unpacked.size())))
              != std::string::npos);
        CHECK(info.find(cases[i].verdict) != std::string::npos);

        CHECK(model.rowCount(module) == 0);
        CHECK(model.compressed(module));
        CHECK(model.uncompressedData(module) == toBytes(unpacked));
    }
}

// An entry of an ME 6 to 10 manifest describing a module, whose flags hold its compression in bits 4 to 6
static std::string meModuleEntry(const std::string & name, const std::string & unpacked, const UINT32 offset,
                                 const size_t packedSize, const UINT8 compression, const size_t entrySize)
{
    std::string entry(entrySize, '\0');
    entry.replace(0x00, 4, "$MME");
    entry.replace(0x04, name.size(), name);
    entry.replace(0x14, SHA256_HASH_SIZE, reversedDigest(unpacked, SHA256_HASH_SIZE));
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
static std::string meCodePartition(const bool txe)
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
    const std::string hash = reversedDigest(partition.substr(manifestSize), SHA256_HASH_SIZE);
    partition.replace(sizesOffset + 0x14, hash.size(), std::string(hash.rbegin(), hash.rend()));
    put(partition, sizesOffset + 0x3C, 0x10001, 4);
    return partition;
}

// Parses an ME region with that partition and returns the partition's item and the messages
static UModelIndex parseMeCodePartition(const std::string & partition, TreeModel & model,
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
static std::vector<std::string> childItems(const TreeModel & model, const UModelIndex & index)
{
    std::vector<std::string> items;
    const std::vector<UModelIndex> children = childrenOf(model, index);
    for (size_t i = 0; i < children.size(); i++)
        items.push_back(
            str(model.name(children[i])
                + usprintf(" %Xh %Xh", model.offset(children[i]), (UINT32)model.fullSize(children[i]))));
    return items;
}

TEST_CASE("A code partition of ME 6 to 10 shows its manifest and modules")
{
    const std::string partition = meCodePartition(false);
    TreeModel model;
    std::vector<std::string> messages;
    const UModelIndex index = parseMeCodePartition(partition, model, messages);
    REQUIRE(index.isValid());
    CHECK(messages.empty());
    CHECK(str(model.info(index)).find("Version: 6.2.50.1062\nModules: 4") != std::string::npos);
    const std::vector<std::string> items = childItems(model, index);
    REQUIRE(items.size() == 8);
    CHECK(items[0] == "Manifest 0h 4D8h");
    CHECK(items[1] == "Padding 4D8h 128h");
    CHECK(items[2] == "Chunk table 600h 50h");
    CHECK(items[3] == "Huffman data 650h 100h");
    CHECK(items[4].find("HOSTCOMM 750h ") == 0);
    CHECK(items[5].find("Padding ") == 0);
    CHECK(items[6] == "TDT 900h 80h");
    CHECK(items[7] == "Padding 980h 680h");
    const std::vector<UModelIndex> children = childrenOf(model, index);

    // The manifest holds an entry for each module, a blank one and the extensions
    CHECK(model.type(children[0]) == Types::MeModule);
    CHECK(model.subtype(children[0]) == Subtypes::ManifestMeModule);
    const std::vector<std::string> entries = childItems(model, children[0]);
    REQUIRE(entries.size() == 7);
    CHECK(entries[0] == "BUP 290h 60h");
    CHECK(entries[3] == "TDT 3B0h 60h");
    CHECK(entries[4] == "Padding 410h 60h");
    CHECK(entries[5] == "$MCP 470h 44h");
    CHECK(entries[6] == "$UPV 4B4h 24h");
    const std::vector<UModelIndex> entryItems = childrenOf(model, children[0]);
    CHECK(model.type(entryItems[0]) == Types::MeManifestEntry);
    CHECK(model.subtype(entryItems[0]) == Subtypes::ModuleMeManifestEntry);
    const std::string entry = str(model.info(entryItems[0]));
    CHECK(entry.find("Compression algorithm: Huffman\nModule offset: 600h\nPacked size: 80h (128)\n"
                     "Code size: 400h (1024)\nMemory size: 1234h (4660)\nMemory address: 20040000h\n"
                     "Entry point: 20041000h\nFlags: 0003C016h\nUnknown: 3h\nImage hash: ")
          != std::string::npos);
    CHECK(model.subtype(entryItems[5]) == Subtypes::ExtensionMeManifestEntry);
    const std::string sizes = str(model.info(entryItems[5]));
    CHECK(sizes.find("Code size: B28h (2856)\nManifest size: 4D8h (1240)\nPartition offset: 1000h\n"
                     "Partition version: 10001h\nCode hash: ")
          != std::string::npos);
    CHECK(sizes.find(", valid") != std::string::npos);
    CHECK(str(model.info(entryItems[6])).find("LOCL version: 1h\nMDMV version: 10001h") != std::string::npos);

    CHECK(model.subtype(children[2]) == Subtypes::ChunkTableMeModule);
    CHECK(str(model.info(children[2]))
              .find("Chunks: 4\nChunk size: 400h (1024)\nMemory address: 10D00000h\nData offset: 1650h\n"
                    "Data size: 100h (256)\nChipset: PCH A0")
          != std::string::npos);
    CHECK(model.subtype(children[3]) == Subtypes::HuffmanDataMeModule);
    CHECK(str(model.info(children[3])).find("Compression algorithm: Huffman") != std::string::npos);

    // An LZMA module holds its unpacked data, and the hash covers that
    CHECK(model.type(children[4]) == Types::MeModule);
    CHECK(model.subtype(children[4]) == Subtypes::CodeMeModule);
    CHECK(str(model.info(children[4])).find("Compression algorithm: LZMA") != std::string::npos);
    CHECK(str(model.info(children[4])).find(", valid for the uncompressed data") != std::string::npos);
    CHECK(model.rowCount(children[4]) == 0);
    CHECK(model.uncompressedData(children[4]) == toBytes(unpackedCseModule()));
    CHECK(str(model.info(children[6])).find("Compression algorithm: None\nImage hash: ") != std::string::npos);
    CHECK(str(model.info(children[6])).find(", valid") != std::string::npos);
}

TEST_CASE("A code partition of TXE 1 and 2 shows its modules")
{
    // With one module, the blank entry tells how long entries are
    std::string single = meCodePartition(true);
    put(single, 0x20, 1, 4);
    single.replace(0x290 + 0x80, 0x80, std::string(0x80, '\xFF'));
    const std::string partitions[] = { meCodePartition(true), single };
    for (size_t i = 0; i < 2; i++) {
        TreeModel model;
        std::vector<std::string> messages;
        const UModelIndex index = parseMeCodePartition(partitions[i], model, messages);
        REQUIRE(index.isValid());
        CHECK(messages.empty());
        const std::vector<UModelIndex> children = childrenOf(model, index);
        REQUIRE(children.size() == (i == 0 ? 6 : 4));
        const std::vector<std::string> entries = childItems(model, children[0]);
        REQUIRE(entries.size() == (i == 0 ? 5 : 4));
        CHECK(entries[0] == "HOSTCOMM 290h 80h");
        CHECK(entries[i == 0 ? 2 : 1] == (i == 0 ? "Padding 390h 80h" : "Padding 310h 100h"));
        CHECK(entries[i == 0 ? 3 : 2] == "$MCP 410h 44h");
        CHECK(str(model.info(children[2])).find(", valid for the uncompressed data") != std::string::npos);
        CHECK(model.rowCount(children[2]) == 0);
        CHECK(model.uncompressedData(children[2]) == toBytes(unpackedCseModule()));
    }
}

TEST_CASE("The name of the one module in a LOCL or WCOD partition of ME 6 to 10 is its Text")
{
    const struct {
        const char* partition;
        const char* module;
        UINT32 modules;
        const char* text;
    } cases[] = {
        { "LOCL", "LOCL_FR", 1, "LOCL_FR" },
        { "WCOD", "WCOD_PUMA", 1, "WCOD_PUMA" },
        { "LOCL", "LOCL_FR", 2, "" },
        { "IGRT", "IGRT_BUP", 1, "" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string partition = meCodePartition(true);
        if (cases[i].modules == 1)
            partition.replace(0x290 + 0x80, 0x80, std::string(0x80, '\xFF'));
        put(partition, 0x20, cases[i].modules, 4);
        partition.replace(0x284, 4, cases[i].partition);
        partition.replace(0x294, 16, (cases[i].module + std::string(16, '\0')).substr(0, 16));
        TreeModel model;
        std::vector<std::string> messages;
        const UModelIndex index = parseMeCodePartition(partition, model, messages);
        REQUIRE(index.isValid());
        CHECK(messages.empty());
        CHECK(str(model.text(index)) == cases[i].text);
        const std::string line = std::string("\nModule name: ") + cases[i].module;
        CHECK((str(model.info(index)).find(line) != std::string::npos) == (i < 2));
    }
}

TEST_CASE("Damaged modules of an ME code partition get a message, erased ones don't")
{
    // A changed byte in the stored module
    std::string changed = meCodePartition(false);
    changed[0x910] = 'x';
    // LZMA data that doesn't unpack
    std::string broken = meCodePartition(false);
    broken.replace(0x750, 0x20, std::string(0x20, 'x'));
    // LZMA data that unpacks to nothing
    std::string empty = meCodePartition(false);
    empty.replace(0x750, 0x20, std::string(0x20, '\0'));
    // A changed byte in the Huffman data, which only the hash of all the code covers
    std::string huffman = meCodePartition(false);
    huffman[0x700] = 'x';
    // A module that ends behind the partition, and one that starts in another module
    std::string outside = meCodePartition(false);
    put(outside, 0x290 + 3 * 0x60 + 0x38, 0xFC0, 4);
    std::string inside = meCodePartition(false);
    put(inside, 0x290 + 3 * 0x60 + 0x38, 0x760, 4);
    const struct {
        std::string partition;
        std::vector<std::string> expected;
    } cases[] = { { changed, { "module doesn't match its image hash" } },
                  { broken, { "decompression failed" } },
                  { empty, { "decompressed data is empty" } },
                  { huffman, { "code hash of the partition is invalid" } },
                  { outside, { "TDT doesn't fit into its partition, skipped" } },
                  { inside, { "TDT starts in another module, skipped" } } };
    for (size_t i = 0; i < 6; i++) {
        CAPTURE(i);
        TreeModel model;
        std::vector<std::string> messages;
        REQUIRE(parseMeCodePartition(cases[i].partition, model, messages).isValid());
        REQUIRE(messages.size() == cases[i].expected.size());
        for (size_t j = 0; j < messages.size(); j++) {
            bool found = false;
            for (size_t k = 0; k < messages.size(); k++)
                found = found || messages[k].find(cases[i].expected[j]) != std::string::npos;
            CHECK(found);
        }
    }

    // Tools that clean an ME erase whole modules, which makes the code hash invalid as well
    std::string erased = meCodePartition(false);
    erased.replace(0x750, 0x1B0, std::string(0x1B0, '\xFF'));
    TreeModel model;
    std::vector<std::string> messages;
    const UModelIndex index = parseMeCodePartition(erased, model, messages);
    REQUIRE(index.isValid());
    CHECK(messages.empty());
    const std::vector<std::string> items = childItems(model, index);
    REQUIRE(items.size() == 8);
    CHECK(items[4].find("HOSTCOMM 750h ") == 0);
    const UModelIndex manifest = model.index(0, 0, index);
    CHECK(str(model.info(model.index(5, 0, manifest))).find(", invalid, should be ") != std::string::npos);
}

TEST_CASE("Huffman modules of an ME code partition without a chunk table stay a padding")
{
    std::string partition = meCodePartition(false);
    partition.replace(0x600, 4, "XXXX");
    TreeModel model;
    std::vector<std::string> messages;
    const UModelIndex index = parseMeCodePartition(partition, model, messages);
    REQUIRE(index.isValid());
    const std::vector<std::string> items = childItems(model, index);
    REQUIRE(items.size() == 6);
    CHECK(items[0] == "Manifest 0h 4D8h");
    CHECK(items[1] == "Padding 4D8h 278h");
    CHECK(items[2].find("HOSTCOMM 750h ") == 0);
}

TEST_CASE("Two CSE partition entries for the same bytes are one module, without a message")
{
    // The entry of another place inside the module still gets one
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        std::string file = cseModuleFile(std::string(0x300, 'm'), CPD_EXT_MODULE_COMPRESSION_TYPE_UNCOMPRESSED, 0,
                                         std::string(SHA256_HASH_SIZE, '\0'));
        // The manifest moves behind the fourth entry
        put(file, 0x04, 4, 4);
        const std::string manifest = file.substr(0x60, 0x80);
        file.replace(0x60, 0x80, std::string(0x80, '\0'));
        file.replace(0x80, 0x80, manifest);
        put(file, 0x14 + 12, 0x80, 4);
        put(file, 0x14 + 16, 0x80, 4);
        file.replace(0x14 + 24 * 3, 6, "second");
        put(file, 0x14 + 24 * 3 + 12, 0x200 + 0x100 * i, 4);
        put(file, 0x14 + 24 * 3 + 16, 0x300 - 0x100 * i, 4);
        TreeModel model;
        std::vector<std::string> messages;
        const UModelIndex module = parseCseModule(file, model, messages);
        REQUIRE(module.isValid());
        CHECK(model.offset(module) == 0x200);
        size_t inside = 0;
        for (size_t k = 0; k < messages.size(); k++)
            inside += messages[k].find("inside another CPD partition") != std::string::npos ? 1 : 0;
        CHECK(inside == i);
    }
}

TEST_CASE("An LZMA module of a CSE partition that matches neither hash or doesn't unpack gets a message")
{
    TreeModel model;
    std::vector<std::string> messages;
    UModelIndex module = parseCseModule(
        cseModuleFile(cseModule(), CPD_EXT_MODULE_COMPRESSION_TYPE_LZMA, 0, std::string(SHA256_HASH_SIZE, 'h')),
        model, messages);
    REQUIRE(module.isValid());
    CHECK_FALSE(model.hasEmptyUncompressedData(module));
    CHECK(str(model.info(module)).find(", invalid, should be ") != std::string::npos);
    REQUIRE(messages.size() == 1);
    CHECK(messages[0].find("image hash") != std::string::npos);

    // Without the three zero bytes after the LZMA header this isn't the layout CSE modules use
    std::string other = cseModule();
    other[13] = 1;
    TreeModel otherModel;
    messages.clear();
    module = parseCseModule(
        cseModuleFile(other, CPD_EXT_MODULE_COMPRESSION_TYPE_LZMA, 0, reversedDigest(other, SHA256_HASH_SIZE)),
        otherModel, messages);
    REQUIRE(module.isValid());
    CHECK(otherModel.hasEmptyUncompressedData(module));
    REQUIRE(messages.size() == 1);
    CHECK(messages[0].find("decompression failed") != std::string::npos);
}

TEST_CASE("Encrypted, erased and uncompressed modules of a CSE partition stay as they are")
{
    const std::string hash = reversedDigest(unpackedCseModule(), SHA256_HASH_SIZE);
    const std::string files[] = {
        cseModuleFile(cseModule(), CPD_EXT_MODULE_COMPRESSION_TYPE_LZMA, 1, hash),
        cseModuleFile(std::string(0x100, '\xFF'), CPD_EXT_MODULE_COMPRESSION_TYPE_LZMA, 0, hash),
        cseModuleFile(unpackedCseModule(), CPD_EXT_MODULE_COMPRESSION_TYPE_UNCOMPRESSED, 0, hash)
    };
    for (size_t i = 0; i < 3; i++) {
        TreeModel model;
        std::vector<std::string> messages;
        const UModelIndex module = parseCseModule(files[i], model, messages);
        REQUIRE(module.isValid());
        CHECK(messages.empty());
        CHECK(model.hasEmptyUncompressedData(module));
        CHECK_FALSE(model.compressed(module));
    }
}

// Huffman codewords, given as digits, as bytes with the highest bit first
static std::string packBits(const std::string & bits)
{
    std::string packed((bits.size() + 7) / 8, '\0');
    for (size_t i = 0; i < bits.size(); i++)
        packed[i / 8] = (char)(packed[i / 8] | (bits[i] == '1' ? 0x80 >> (i % 8) : 0));
    return packed;
}

static std::string repeated(const std::string & codeword, const size_t count)
{
    std::string bits;
    for (size_t i = 0; i < count; i++)
        bits += codeword;
    return bits;
}

// A Huffman module of two 1000h-byte pages, the first packed as code and the second as data, with the codes of
// ME 11 or ME 12: some symbols, among them those of the longest codewords, then zeros
static std::string huffmanModule(const bool me11)
{
    const std::string code = me11
        ? std::string(15, '0') + "1111101" + repeated("1111111", 1022) + "1111110"
        : std::string(17, '0') + std::string(16, '0') + "1" + "1111101" + repeated("1111111", 1361) + "10101111";
    const std::string data = me11
        ? std::string(15, '0') + "1111100" + repeated("1111111", 1022) + "1111110"
        : std::string(17, '0') + std::string(16, '0') + "1" + "1111101" + repeated("1111111", 1361) + "011100010";
    const std::string codePage = packBits(code);
    std::string table(8, '\0');
    put(table, 0, 0x40000000, 4);
    put(table, 4, 0xC0000000 + codePage.size(), 4);
    return table + codePage + packBits(data);
}

static std::string unpackedHuffmanModule(const bool me11)
{
    const std::string code =
        me11 ? std::string("\xFF\xFF\x42\xFF\xFF", 5) : std::string("\0\0\0\0\0\0\0\0\x00\xE8\xD7\x04", 12);
    const std::string data =
        me11 ? std::string("\x00\x00\x44\xFF\xFF", 5) : std::string("\0\0\0\x01\0\0\0\x02\x00\x8B\x5D\x04", 12);
    return padTo(code, 0x1000, '\0') + padTo(data, 0x1000, '\0');
}

// A CSE partition file of the version given, holding a Huffman module with the codes of ME 11 or ME 12 that
// unpacks to the size given. Without metadata, its item runs past its data into FFh bytes
static std::string cseHuffmanFile(const std::string & module, const bool me11, const UINT16 major,
                                  const UINT16 minor, const bool metadata, const UINT32 size = 0x2000,
                                  const UINT8 encryption = 0)
{
    const std::string hash = reversedDigest(unpackedHuffmanModule(me11), SHA256_HASH_SIZE);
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

TEST_CASE("A Huffman module of a CSE partition holds its unpacked data")
{
    // The version of the partition's manifest tells the codes, and a module without metadata takes its size from
    // the partition table
    const struct {
        UINT16 major;
        UINT16 minor;
        bool me11;
    } versions[] = { { 11, 8, true },  { 4, 1, true },   { 14, 5, true },
                     { 12, 0, false }, { 14, 1, false }, { 16, 1, false } };
    for (size_t i = 0; i < 12; i++) {
        const bool metadata = i % 2 == 0;
        const bool me11 = versions[i / 2].me11;
        TreeModel model;
        std::vector<std::string> messages;
        const UModelIndex module = parseCseModule(
            cseHuffmanFile(huffmanModule(me11), me11, versions[i / 2].major, versions[i / 2].minor, metadata),
            model, messages);
        REQUIRE(module.isValid());
        CHECK(messages.empty());
        const std::string info = str(model.info(module));
        CHECK(info.find("Compression algorithm: Huffman") != std::string::npos);
        CHECK(model.rowCount(module) == 0);
        CHECK(model.uncompressedData(module) == toBytes(unpackedHuffmanModule(me11)));
        CHECK((info.find(", valid for the uncompressed data") != std::string::npos) == metadata);
    }
}

TEST_CASE("A damaged Huffman module of a CSE partition gets a message, an encrypted or erased one doesn't")
{
    // A page with another code than the two known, pages out of order, a page whose codewords run past its end,
    // and a size that isn't whole pages
    const std::string module = huffmanModule(true);
    std::string otherCode = module;
    put(otherCode, 0, 0x80000000, 4);
    std::string unordered = module;
    put(unordered, 0, 0x40000400, 4);
    const std::string cut = module.substr(0, module.size() - 1);
    const std::string damaged[] = { cseHuffmanFile(otherCode, true, 11, 8, true),
                                    cseHuffmanFile(unordered, true, 11, 8, true),
                                    cseHuffmanFile(cut, true, 11, 8, true),
                                    cseHuffmanFile(module, true, 11, 8, true, 0x1F00) };
    for (size_t i = 0; i < 4; i++) {
        TreeModel model;
        std::vector<std::string> messages;
        const UModelIndex item = parseCseModule(damaged[i], model, messages);
        REQUIRE(item.isValid());
        CHECK(model.rowCount(item) == 0);
        REQUIRE(messages.size() == 1);
        CHECK(messages[0].find("decompression failed") != std::string::npos);
    }

    const std::string unchanged[] = { cseHuffmanFile(module, true, 11, 8, true, 0x2000, 1),
                                      cseHuffmanFile(std::string(0x100, '\xFF'), true, 11, 8, true),
                                      cseHuffmanFile(std::string(0x100, '\xFF'), true, 11, 8, false) };
    for (size_t i = 0; i < 3; i++) {
        TreeModel model;
        std::vector<std::string> messages;
        const UModelIndex item = parseCseModule(unchanged[i], model, messages);
        REQUIRE(item.isValid());
        CHECK(model.rowCount(item) == 0);
        CHECK(messages.empty());
    }
}

// A boot partition of the named 4000h-byte code partitions from 1000h on, each a volume ending in a volume top
// file, as a version 2 CPD
static std::string bootPartition(const std::vector<std::string> & names)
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

TEST_CASE("Only the IBB loader partitions are mapped below 4 GB, each by its own volume top file")
{
    // The CSE loads the IBB partition to another address, though it lies higher in the image, and a second boot
    // partition holds a second loader
    std::vector<std::string> names;
    names.push_back("IBBL");
    names.push_back("IBB");
    names.push_back("IBBL");
    const UByteArray image = toBytes(bootPartition(names));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(parser.getAddressDiff() == 0x100000000ULL);
    CHECK(mappingsOf(model, model.index(0, 0)).empty());
    const std::vector<std::pair<UModelIndex, UINT64>> diffs = parser.getIndexesAddressDiffs();
    REQUIRE(diffs.size() == 2);

    const UModelIndex root = model.index(0, 0);
    size_t partitions = 0;
    for (int i = 0; i < model.rowCount(root); i++) {
        const UModelIndex partition = model.index(i, 0, root);
        if (model.type(partition) != Types::CpdPartition)
            continue;
        CAPTURE(i);
        partitions++;
        const bool loader = str(model.name(partition)) == "IBBL";
        const std::vector<ADDRESS_MAPPING_RECORD> mappings = mappingsOf(model, partition);
        REQUIRE(mappings.size() == (loader ? 1 : 0));
        const UModelIndex volume = model.index(0, 0, partition);
        REQUIRE(model.type(volume) == Types::Volume);
        const std::string info = str(model.info(volume));
        CHECK((info.find("Header address: FFFFC000h") != std::string::npos) == loader);
        CHECK((info.find("address:") != std::string::npos) == loader);
        if (loader) {
            CHECK(mappings[0].addressDiff == 0x100000000ULL - 0x4000);
            ReferenceTarget target;
            REQUIRE(resolvePhysicalAddress(&model, volume, 0xFFFFC000, target));
            CHECK(target.item == volume);
        }
    }
    CHECK(partitions == 3);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

// A boot partition whose table lists one partition of type 6, an OBB, with the split flags and the data given
static std::string splitBootPartition(const std::string & data, const UINT32 flags)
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

static const UINT32 splitFirstPart = 1;
static const UINT32 splitSecondPart = 2;

// An OBB partition of 5000h bytes: volumes named IBBR at 1000h, OBB at 1800h and NvStorage at 4800h. The files of
// the second one lie at 48h, 460h and 1C78h
static std::string obbPartition()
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
        partition += ffsVolume(i == 1 ? files : std::vector<std::string>(1, files[i]), sizes[i]);
    }
    return partition;
}

TEST_CASE("A partition split over two boot partitions is read as a whole, each item at its place in the image")
{
    // The cut 3000h bytes into the partition goes through the OBB volume and its second file. The second part
    // comes first in the image, at 1000h, and the first part at 4000h
    const std::string whole = obbPartition();
    const std::string bytes = splitBootPartition(whole.substr(0x3000), splitSecondPart)
        + splitBootPartition(whole.substr(0, 0x3000), splitFirstPart);
    const UByteArray image = toBytes(bytes);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());

    const UModelIndex root = model.index(0, 0);
    REQUIRE(model.rowCount(root) == 2);
    const UModelIndex second =
        model.index(model.rowCount(model.index(0, 0, root)) - 1, 0, model.index(0, 0, root));
    const UModelIndex first = model.index(model.rowCount(model.index(1, 0, root)) - 1, 0, model.index(1, 0, root));
    REQUIRE(model.base(second) == 0x1000);
    REQUIRE(model.base(first) == 0x4000);

    // The first part ends with the bytes of the cut entry up to the cut, which holds the whole volume
    REQUIRE(model.rowCount(first) == 4);
    const UModelIndex obb = model.index(3, 0, first);
    CHECK(str(model.name(obb)) == "OBB");
    CHECK(model.base(obb) == 0x5800);
    CHECK(model.body(obb) == toBytes(whole.substr(0x1800, 0x1800)));
    CHECK(model.uncompressedData(obb) == toBytes(whole.substr(0x1800, 0x3000)));
    REQUIRE(model.rowCount(obb) == 1);
    const UModelIndex volume = model.index(0, 0, obb);
    REQUIRE(model.type(volume) == Types::Volume);
    CHECK(model.fullSize(volume) == 0x3000);
    CHECK(countItems(model, Types::File, volume) == 3);
    CHECK_FALSE(model.compressed(volume));

    // Files before, across and after the cut
    const UINT32 bases[] = { 0x5848, 0x5C60, 0x1478 };
    for (int i = 0; i < 3; i++) {
        CAPTURE(i);
        const UModelIndex file = model.index(i, 0, volume);
        CHECK(model.base(file) == bases[i]);
        UINT32 offset = 0;
        CHECK(model.findByBase(bases[i] + 0x20, UModelIndex(), &offset) == file);
        CHECK(offset == 0x20);
        const std::string info = str(model.info(file));
        CHECK(info.find(str(usprintf("Base: %Xh\n", bases[i]))) != std::string::npos);
        CHECK((info.find("Split: 13A0h bytes at base 5C60h, 478h bytes at base 1000h") != std::string::npos)
              == (i == 1));
    }
    UINT32 offset = 0;
    CHECK(model.findByBase(0x1010, UModelIndex(), &offset) == model.index(1, 0, volume));
    CHECK(offset == 0x13B0);

    // The second part holds the rest of the cut entry and the entry behind it
    REQUIRE(model.rowCount(second) == 2);
    const UModelIndex rest = model.index(0, 0, second);
    CHECK(str(model.name(rest)) == "OBB");
    CHECK(str(model.text(rest)) == "");
    CHECK(str(model.info(rest)).find("The whole contents are shown at base ") != std::string::npos);
    CHECK(model.rowCount(rest) == 0);
    CHECK(model.body(rest) == toBytes(whole.substr(0x3000, 0x1800)));
    const UModelIndex storage = model.index(1, 0, second);
    CHECK(str(model.name(storage)) == "NvStorage");
    CHECK(model.base(storage) == 0x2800);
    CHECK(countItems(model, Types::Volume, storage) == 1);

    // One message tells what happened, at the item that shows the whole
    const std::vector<Message> messages = parser.getMessages();
    REQUIRE(messages.size() == 1);
    CHECK(str(messages[0].text).find("split") != std::string::npos);
    CHECK(messages[0].index == obb);
}

TEST_CASE("The brute-force search takes the cut entry of a split partition as a whole")
{
    // The last file of the volume lies whole in the second part, where it is shown already. Data of unknown
    // meaning in place of the volume is searched, and the second file in it goes across the cut
    const std::string whole = obbPartition();
    std::string unknown = whole;
    unknown.replace(0x1800, 0x3000, std::string(0x3000, 'j'));
    const std::string run =
        ffsFile(0x22, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, std::string(36, 'x')))
        + ffsFile(0x33, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, std::string(36, 'y')));
    unknown.replace(0x3000 - 0x60, run.size(), run);

    const std::string partitions[] = { whole, unknown };
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        const UByteArray image = toBytes(splitBootPartition(partitions[i].substr(0x3000), splitSecondPart)
                                         + splitBootPartition(partitions[i].substr(0, 0x3000), splitFirstPart));
        TreeModel model;
        FfsParser parser(&model);
        parser.setBruteForce(true);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());

        const UModelIndex root = model.index(0, 0);
        const UModelIndex firstStore = model.index(1, 0, root);
        const UModelIndex first = model.index(model.rowCount(firstStore) - 1, 0, firstStore);
        const UModelIndex secondStore = model.index(0, 0, root);
        const UModelIndex second = model.index(model.rowCount(secondStore) - 1, 0, secondStore);
        const UModelIndex obb = model.index(model.rowCount(first) - 1, 0, first);
        REQUIRE(str(model.name(obb)) == "OBB");
        const UModelIndex rest = model.index(0, 0, second);
        REQUIRE(str(model.name(rest)) == "OBB");
        CHECK(model.rowCount(rest) == 0);
        CHECK(countItems(model, Types::File, obb) == (i == 0 ? 3 : 2));
        CHECK(parser.getBruteForceFinds().size() == (i == 0 ? 0 : 2));
    }
}

TEST_CASE("Parts of a split partition that don't make a whole are read on their own")
{
    const std::string whole = obbPartition();
    const std::string first = splitBootPartition(whole.substr(0, 0x3000), splitFirstPart);
    const std::string second = splitBootPartition(whole.substr(0x3000), splitSecondPart);
    // No second part, two of them, one too short for the directory, and one longer than it by a whole page
    const std::string images[] = {
        first, second + second + first, splitBootPartition(whole.substr(0x3000, 0x1F00), splitSecondPart) + first,
        splitBootPartition(whole.substr(0x3000) + std::string(0x1000, '\xFF'), splitSecondPart) + first
    };
    for (size_t i = 0; i < 4; i++) {
        CAPTURE(i);
        const UByteArray image = toBytes(images[i]);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        // The volume of the first part that isn't cut, and the one in each second part
        CHECK(countItems(model, Types::Volume) >= (i == 0 ? 1 : 2));
        bool truncated = false;
        const std::vector<Message> messages = parser.getMessages();
        for (size_t k = 0; k < messages.size(); k++) {
            const std::string message = str(messages[k].text);
            CHECK(message.find("split") == std::string::npos);
            truncated = truncated || message.find("can't fit into its region, truncated") != std::string::npos;
        }
        CHECK(truncated);
    }
}

TEST_CASE("The boot path of an Intel image is a recovery path")
{
    // The ACM file at 48h, both startup ACM entries pointing into its header, then the FIT file at 160h with
    // the table in its body at 178h
    std::vector<std::pair<UINT64, UINT8>> entries;
    entries.push_back(std::make_pair(topAddress(0x10000, 0x48), (UINT8)INTEL_FIT_TYPE_STARTUP_AC_MODULE));
    entries.push_back(std::make_pair(topAddress(0x10000, 0x50), (UINT8)INTEL_FIT_TYPE_STARTUP_AC_MODULE));
    std::vector<std::string> files;
    files.push_back(ffsFile(0x47, EFI_FV_FILETYPE_RAW, std::string(0x100, 'a')));
    files.push_back(ffsFile(0x46, EFI_FV_FILETYPE_RAW, fitTable(entries)));
    const UByteArray image = toBytes(topVolume(files, topAddress(0x10000, 0x178)));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);

    const UModelIndex volume = firstItem(model, Types::Volume);
    REQUIRE(volume.isValid());
    CHECK(recoveryPathCount(model, volume, RecoveryPathReasons::ResetVectorVolume) == 1);
    const std::vector<std::pair<std::vector<UString>, UModelIndex>> fit = parser.getFitTable();
    REQUIRE(fit.size() == 3);
    CHECK(recoveryPathCount(model, fit[0].second, RecoveryPathReasons::Fit) == 1);
    const UModelIndex acm = model.index(0, 0, volume);
    CHECK(fit[1].second == acm);
    CHECK(fit[2].second == acm);
    CHECK(recoveryPathCount(model, acm, RecoveryPathReasons::Acm) == 1);
    CHECK(model.records(acm, RecordKinds::RecoveryPath).size() == 1);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("The descriptor and ME regions are recovery paths")
{
    const UByteArray image = toBytes(intelImage(false));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex root = model.index(0, 0);
    REQUIRE(model.rowCount(root) == 3);
    const UModelIndex descriptor = model.index(0, 0, root);
    const UModelIndex me = model.index(1, 0, root);
    const UModelIndex bios = model.index(2, 0, root);
    REQUIRE(model.subtype(descriptor) == Subtypes::DescriptorRegion);
    REQUIRE(model.subtype(me) == Subtypes::MeRegion);
    REQUIRE(model.subtype(bios) == Subtypes::BiosRegion);
    CHECK(recoveryPathCount(model, descriptor, RecoveryPathReasons::Descriptor) == 1);
    CHECK(recoveryPathCount(model, me, RecoveryPathReasons::MeRegion) == 1);
    CHECK(model.records(bios, RecordKinds::RecoveryPath).empty());
    CHECK(ParserInvariants(&model).verify(image).empty());
}

// An $IMD record of the given name, version 5.9.69.0 and value, followed by its properties
static std::string imdRecord(const std::string & name, const UINT16 value, const std::string & properties = "")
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

static std::string imdProperty(const std::string & key, const std::string & value)
{
    return std::string(1, (char)key.size()) + key + std::string(1, (char)value.size()) + value;
}

// An $IMD directory of the given records with its CRC-32, at the start of region 2 of the Intel image above
static std::string imdImage(const std::vector<std::string> & records)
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

TEST_CASE("Region 2 holding an $IMD directory is an IMD region whose directory has its records as entries")
{
    std::vector<std::string> records;
    records.push_back(imdRecord("layout", 0));
    records.push_back(imdRecord("bios", 0x1E,
                                imdProperty("cpu_id", std::string(1, '\0'))
                                    + imdProperty("platform_id", "\x95")
                                    + imdProperty("other_id", "\x07")));
    const UByteArray image = toBytes(imdImage(records));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex region = model.index(1, 0, model.index(0, 0));
    REQUIRE(model.subtype(region) == Subtypes::ImdRegion);
    CHECK(str(model.name(region)) == "IMD region");
    REQUIRE(model.rowCount(region) == 2);
    CHECK(model.type(model.index(1, 0, region)) == Types::Padding);

    const UModelIndex directory = model.index(0, 0, region);
    CHECK(model.type(directory) == Types::DirectoryTable);
    CHECK(model.subtype(directory) == Subtypes::ImdDirectory);
    CHECK(str(model.name(directory)) == "$IMD directory");
    CHECK(model.headerSize(directory) == sizeof(IMD_HEADER));
    CHECK(str(model.info(directory)).find("Records: 2") != std::string::npos);
    REQUIRE(model.rowCount(directory) == 2);
    const UModelIndex layout = model.index(0, 0, directory);
    CHECK(model.type(layout) == Types::DirectoryTableEntry);
    CHECK(str(model.name(layout)) == "layout");
    CHECK(str(model.info(layout)).find("Type: 2\nVersion: 5.9.69.0\nValue: 0h\nUnknown: 0h") != std::string::npos);
    const UModelIndex bios = model.index(1, 0, directory);
    CHECK(str(model.name(bios)) == "bios");
    CHECK(model.headerSize(bios) == sizeof(IMD_RECORD));
    CHECK(str(model.info(bios)).find("Value: 1Eh\nUnknown: 0h\nCPU_ID: 00\nPlatform_ID: 95\nOther_ID: 07")
          != std::string::npos);

    CHECK_FALSE(hasMessage(parser, "ME region"));
    CHECK(recoveryPathCount(model, region, RecoveryPathReasons::MeRegion) == 0);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("An $IMD directory whose CRC-32 is wrong leaves region 2 an ME region")
{
    std::string bytes = imdImage(std::vector<std::string>(1, imdRecord("layout", 0)));
    bytes[0x100C] ^= 1;
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(bytes)) == U_SUCCESS);
    CHECK(model.subtype(model.index(1, 0, model.index(0, 0))) == Subtypes::MeRegion);
}

TEST_CASE("An $IMD record that runs past the directory ends the table, and the rest of it is padding")
{
    std::string record = imdRecord("layout", 0);
    put(record, 1, 0x100, 2);
    const UByteArray image = toBytes(imdImage(std::vector<std::string>(1, record)));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex region = model.index(1, 0, model.index(0, 0));
    REQUIRE(model.subtype(region) == Subtypes::ImdRegion);
    const UModelIndex directory = model.index(0, 0, region);
    CHECK(str(model.info(directory)).find("Records: 0") != std::string::npos);
    REQUIRE(model.rowCount(directory) == 1);
    CHECK(model.type(model.index(0, 0, directory)) == Types::Padding);
    CHECK(hasMessage(parser, "$IMD record at 10h doesn't fit in the directory"));
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("$IMD properties that run past their record are reported, and the record is still an entry")
{
    // The value's length byte says two bytes, but only one is left in the record
    std::string properties = imdProperty("cpu_id", std::string(2, '\0'));
    properties.resize(properties.size() - 1);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(imdImage(std::vector<std::string>(1, imdRecord("bios", 0x1E, properties)))))
            == U_SUCCESS);
    const UModelIndex directory = model.index(0, 0, model.index(1, 0, model.index(0, 0)));
    REQUIRE(model.rowCount(directory) == 1);
    const UModelIndex bios = model.index(0, 0, directory);
    CHECK(str(model.name(bios)) == "bios");
    CHECK(str(model.info(bios)).find("CPU_ID") == std::string::npos);
    CHECK(hasMessage(parser, "properties of $IMD record at 10h run past it"));
}

TEST_CASE("An AMD image's entry table and first-level directories are recovery paths")
{
    const std::string bytes = amdImageWithCompressedBios(0x9BFFFE0, false);
    REQUIRE(!bytes.empty());
    const UByteArray image = toBytes(bytes);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);

    // The directories are no larger than their tables, so the tables themselves carry the records
    REQUIRE_FALSE(firstItem(model, Types::DirectoryRegion).isValid());
    const UModelIndex fet = firstOfSubtype(model, Types::DirectoryTable, Subtypes::FirmwareEntryTable);
    const UModelIndex psp = firstOfSubtype(model, Types::DirectoryTable, Subtypes::PSPDirectory);
    const UModelIndex bios = firstOfSubtype(model, Types::DirectoryTable, Subtypes::BIOSDirectory);
    REQUIRE(fet.isValid());
    REQUIRE(psp.isValid());
    REQUIRE(bios.isValid());
    CHECK(recoveryPathCount(model, fet, RecoveryPathReasons::AmdEmbeddedFirmware) == 1);
    CHECK(model.records(fet, RecordKinds::RecoveryPath).size() == 1);
    CHECK(recoveryPathCount(model, psp, RecoveryPathReasons::AmdDirectory) == 1);
    CHECK(recoveryPathCount(model, bios, RecoveryPathReasons::AmdDirectory) == 1);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("A BIOS directory entry of type 99h is named Video BIOS only for a display controller's ROM")
{
    // A PCI expansion ROM with its PCI data structure at 40h, of a display controller, and one of a network
    // controller
    std::string video(0x200, '\0');
    put(video, 0, PCI_EXPANSION_ROM_SIGNATURE, 2);
    put(video, PCI_EXPANSION_ROM_PCIR_OFFSET, 0x40, 2);
    put(video, 0x40, PCI_DATA_STRUCTURE_SIGNATURE, 4);
    video[0x40 + PCI_DATA_STRUCTURE_BASE_CLASS_OFFSET] = PCI_BASE_CLASS_DISPLAY;
    std::string network = video;
    network[0x40 + PCI_DATA_STRUCTURE_BASE_CLASS_OFFSET] = 0x02;
    const UINT8 types[] = { AMD_BIOS_TYPE_99, AMD_BIOS_TYPE_99, AMD_BIOS_HW_IPCFG };
    const std::string files[] = { video, network, std::string(0x100, 'h') };
    std::string image(0x40000, '\xFF');
    std::vector<std::string> entries;
    for (size_t i = 0; i < 3; i++) {
        const UINT32 offset = 0x23000 + 0x1000 * (UINT32)i;
        image.replace(offset, files[i].size(), files[i]);
        std::string entry(24, '\0');
        entry[0] = (char)types[i];
        put(entry, 4, files[i].size(), 4);
        put(entry, 8, 0xFFFC0000 + offset, 8);
        put(entry, 16, 0xFFFFFFFFFFFFFFFFULL, 8);
        entries.push_back(entry);
    }
    placeAmdDirectories(image, entries);
    const UByteArray bytes = toBytes(image);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(bytes) == U_SUCCESS);
    const UModelIndex bios = firstOfSubtype(model, Types::DirectoryTable, Subtypes::BIOSDirectory);
    REQUIRE(bios.isValid());
    REQUIRE(model.rowCount(bios) == 3);
    CHECK(model.name(model.index(0, 0, bios)) == UString("1 - Video BIOS"));
    CHECK(model.name(model.index(1, 0, bios)) == UString("2 - unknown"));
    CHECK(model.name(model.index(2, 0, bios)) == UString("3 - HW IP configuration"));
    CHECK(ParserInvariants(&model).verify(bytes).empty());
}

// A record of a Lenovo LENV store before it is XORed: a GUID of the given byte, the data size and the data
static std::string lenvRecord(const UINT8 guidByte, const std::string & data)
{
    std::string record = std::string(16, (char)guidByte) + std::string(8, '\0') + data;
    put(record, 16, data.size(), 8);
    return record;
}

// A 1000h copy of a LENV store: its header, then the records and the zeros after them XORed with the key. The
// checksum is the 16-bit sum of the stored bytes after the header
static std::string lenvCopy(const UINT32 sequence, const UINT32 count, const UINT8 key,
                            const std::string & records)
{
    std::string copy(0x1000, '\0');
    copy.replace(0, 4, "LENV");
    put(copy, 4, sequence, 4);
    put(copy, 8, count, 4);
    copy[0xD] = (char)key;
    UINT16 sum = 0;
    for (size_t i = 0x10; i < copy.size(); i++) {
        copy[i] = (char)((i - 0x10 < records.size() ? (UINT8)records[i - 0x10] : 0) ^ key);
        sum = (UINT16)(sum + (UINT8)copy[i]);
    }
    put(copy, 0xE, sum, 2);
    return copy;
}

// LENV store copies at the start of an image, then an empty volume
static UByteArray lenvImage(const std::string & copies)
{
    return toBytes(copies + ffsVolume(std::vector<std::string>()));
}

TEST_CASE("A LENV store copy shows its records, decoded with the key in its header")
{
    const std::string records = lenvRecord(0x11, "Model name") + lenvRecord(0x22, std::string("\x01\x00\xFF", 3));
    const UByteArray image =
        lenvImage(lenvCopy(0x21, 2, 0x5A, records) + lenvCopy(0x20, 1, 0x5A, lenvRecord(0x11, "Model name")));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(countItems(model, Types::DirectoryTable) == 2);
    const UModelIndex store = firstItem(model, Types::DirectoryTable);
    REQUIRE(store.isValid());
    CHECK(model.subtype(store) == Subtypes::LenvStore);
    CHECK(str(model.name(store)) == "LENV store");
    CHECK(model.header(store) == image.left(0x10));
    CHECK(model.body(store) == image.mid(0x10, 0xFF0));
    CHECK(model.compressed(store));
    CHECK(model.uncompressedData(store) == toBytes(records + std::string(0xFF0 - records.size(), '\0')));
    const std::string info = str(model.info(store));
    CHECK(info.find("Sequence: 21h\nRecord count: 2\nReserved: 00h\nXOR key: 5Ah\nChecksum: ")
          != std::string::npos);
    CHECK(info.find("h, valid") != std::string::npos);

    REQUIRE(model.rowCount(store) == 3);
    const UModelIndex first = model.index(0, 0, store);
    CHECK(model.type(first) == Types::DirectoryTableEntry);
    CHECK(model.subtype(first) == Subtypes::LenvStore);
    CHECK(str(model.name(first)) == "11111111-1111-1111-1111-111111111111");
    CHECK(model.offset(first) == 0x10);
    CHECK(model.header(first).size() == 0x18);
    CHECK(model.body(first) == toBytes("Model name"));
    CHECK(str(model.info(first)).find("Data size: Ah (10)\nText: Model name") != std::string::npos);
    const UModelIndex second = model.index(1, 0, store);
    CHECK(model.offset(second) == 0x10 + 0x18 + 10);
    CHECK(str(model.info(second)).find("Text:") == std::string::npos);
    const UModelIndex rest = model.index(2, 0, store);
    CHECK(model.type(rest) == Types::FreeSpace);
    CHECK(model.offset(rest) == 0x10 + records.size());
    CHECK_FALSE(hasMessage(parser, "LENV"));
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("An empty LENV store holds erased bytes and no checksum")
{
    const std::string copy = std::string("LENV") + std::string(12, '\0') + std::string(0xFF0, '\xFF');
    const UByteArray image = lenvImage(copy + copy);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(countItems(model, Types::DirectoryTable) == 2);
    const UModelIndex store = firstItem(model, Types::DirectoryTable);
    REQUIRE(store.isValid());
    CHECK_FALSE(model.compressed(store));
    CHECK(str(model.info(store)).find("Checksum: 0000h, the store is empty") != std::string::npos);
    REQUIRE(model.rowCount(store) == 1);
    CHECK(model.type(model.index(0, 0, store)) == Types::FreeSpace);
    CHECK_FALSE(hasMessage(parser, "LENV"));
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("A LENV store with a wrong checksum is still a store, and says so")
{
    std::string copy = lenvCopy(1, 1, 0x21, lenvRecord(0x11, "abc"));
    const UINT16 right = (UINT16)((UINT8)copy[0xE] | ((UINT8)copy[0xF] << 8));
    copy[0xE] ^= 1;
    const UByteArray image = lenvImage(copy);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex store = firstItem(model, Types::DirectoryTable);
    REQUIRE(store.isValid());
    CHECK(str(model.info(store)).find(str(usprintf(", invalid, should be %04Xh", right))) != std::string::npos);
    CHECK(hasMessage(parser, "LENV store checksum is invalid"));
    CHECK(model.rowCount(store) == 2);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("A LENV record that runs past the store ends the records, and the rest of the store is padding")
{
    std::string records = lenvRecord(0x11, "abc") + lenvRecord(0x22, "");
    put(records, 0x18 + 3 + 16, 0x1000, 8);
    const UByteArray image = lenvImage(lenvCopy(1, 2, 0x21, records));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex store = firstItem(model, Types::DirectoryTable);
    REQUIRE(store.isValid());
    REQUIRE(model.rowCount(store) == 2);
    CHECK(model.type(model.index(1, 0, store)) == Types::Padding);
    CHECK(model.offset(model.index(1, 0, store)) == 0x10 + 0x18 + 3);
    CHECK(hasMessage(parser, "LENV record at 2Bh doesn't fit in the store"));
    CHECK_FALSE(hasMessage(parser, "header counts"));
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("A LENV store whose header counts more records than it holds says so")
{
    const UByteArray image = lenvImage(lenvCopy(1, 3, 0x21, lenvRecord(0x11, "abc") + lenvRecord(0x22, "de")));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex store = firstItem(model, Types::DirectoryTable);
    REQUIRE(store.isValid());
    CHECK(model.rowCount(store) == 3);
    CHECK(hasMessage(parser, "LENV store holds 2 records, its header counts 3"));
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("A LENV record of software licensing data shows its fields and the product key")
{
    std::string data(20, '\0');
    put(data, 0, 1, 4);
    put(data, 8, 1, 4);
    put(data, 16, 29, 4);
    data += "AAAAA-BBBBB-CCCCC-DDDDD-EEEEE";
    const UByteArray image = lenvImage(lenvCopy(1, 1, 0x21, lenvRecord(0x11, data)));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex store = firstItem(model, Types::DirectoryTable);
    REQUIRE(store.isValid());
    REQUIRE(model.rowCount(store) == 2);
    CHECK(
        str(model.info(model.index(0, 0, store)))
            .find("Data size: 31h (49)\nLicensing data version: 1\nLicensing data type: 1\nLicensing data length: "
                  "1Dh (29)\nProduct key: AAAAA-BBBBB-CCCCC-DDDDD-EEEEE")
        != std::string::npos);
}

// An entry of HP's ROM layout table: the type, address and size of a flash region, and a reserved field
static std::string hpLayoutEntry(const UINT32 type, const UINT32 address, const UINT32 size)
{
    std::string entry(16, '\0');
    put(entry, 0, type, 4);
    put(entry, 4, address, 4);
    put(entry, 8, size, 4);
    return entry;
}

// HP's ROM layout file, GUID A2C45DA7-D068-48F7-8916-8D0573E7D850: a raw file holding the table's signature and
// the bytes given
static std::string hpLayoutFile(const std::string & entries, const char* signature = "$HPROMLAYOUTDXE")
{
    const char guid[] = "\xA7\x5D\xC4\xA2\x68\xD0\xF7\x48\x89\x16\x8D\x05\x73\xE7\xD8\x50";
    return ffsFileWithGuid(std::string(guid, 16), EFI_FV_FILETYPE_RAW, std::string(signature, 16) + entries);
}

TEST_CASE("HP's ROM layout table shows its entries, whose addresses are references to the regions they name")
{
    // A data file at 48h with its body at 60h, then the layout file at 70h with the table in its body at 88h:
    // one entry names the data file's body, one an address below the image
    std::vector<std::string> files;
    files.push_back(ffsFile(0x41, EFI_FV_FILETYPE_RAW, std::string(16, 'x')));
    files.push_back(hpLayoutFile(hpLayoutEntry(0x05, topAddress(0x10000, 0x60), 0x10)
                                 + hpLayoutEntry(0x12, 0xFF000000, 0x1000)
                                 + std::string(16, '\0')));
    const UByteArray image = toBytes(topVolume(files));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex volume = firstItem(model, Types::Volume);
    const UModelIndex dataFile = model.index(0, 0, volume);
    const UModelIndex layoutFile = model.index(1, 0, volume);
    CHECK(str(model.text(layoutFile)) == "HP ROM layout");
    REQUIRE(model.rowCount(layoutFile) == 1);
    const UModelIndex table = model.index(0, 0, layoutFile);
    CHECK(model.type(table) == Types::DirectoryTable);
    CHECK(model.subtype(table) == Subtypes::HpRomLayout);
    CHECK(str(model.name(table)) == "HP ROM layout table");
    CHECK(model.header(table) == toBytes(std::string("$HPROMLAYOUTDXE", 16)));
    CHECK(model.bodySize(table) == 0x20);
    CHECK(model.tail(table) == toBytes(std::string(16, '\0')));
    CHECK(str(model.info(table)).find("Entry count: 2") != std::string::npos);

    REQUIRE(model.rowCount(table) == 2);
    const UModelIndex first = model.index(0, 0, table);
    CHECK(model.type(first) == Types::DirectoryTableEntry);
    CHECK(model.subtype(first) == Subtypes::HpRomLayout);
    CHECK(str(model.name(first)) == "Type 05h");
    CHECK(model.header(first).size() == 16);
    CHECK(str(model.info(first)).find("Type: 05h\nAddress: FFFF0060h\nSize: 10h (16)\nReserved: 00000000h")
          != std::string::npos);

    // The addresses resolve once the image's place in the address space is known
    const std::vector<REFERENCE_RECORD> references = referencesOf(model, first);
    REQUIRE(references.size() == 1);
    CHECK(references[0].field == 4);
    CHECK(references[0].width == 4);
    CHECK(references[0].encoding == ReferenceEncodings::PhysicalAddress);
    CHECK(references[0].value == topAddress(0x10000, 0x60));
    CHECK(references[0].notFound == 0);
    ReferenceTarget target;
    REQUIRE(resolveReference(&model, first, references[0], target));
    CHECK(target.item == dataFile);
    CHECK(target.offset == 0x18);
    const std::vector<REFERENCE_RECORD> outside = referencesOf(model, model.index(1, 0, table));
    REQUIRE(outside.size() == 1);
    CHECK(outside[0].notFound != 0);
    CHECK_FALSE(hasMessage(parser, "HP ROM layout"));
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("HP's ROM layout counts from the end of the BIOS region if only the IBB loader has addresses")
{
    // The BIOS region from 1000h on is a volume with the table, then a boot partition with the loader
    std::vector<std::string> files;
    files.push_back(ffsFile(0x41, EFI_FV_FILETYPE_RAW, std::string(16, 'x')));
    files.push_back(hpLayoutFile(
        hpLayoutEntry(0x05, 0xFFFF9060, 0x10) + hpLayoutEntry(0x12, 0xFFFF8FFF, 0x1000) + std::string(16, '\0')));
    std::vector<std::vector<UINT16>> regions;
    regions.push_back(region(0, 0, 0));
    regions.push_back(region(1, 1, 7));
    const UByteArray image = toBytes(intelDescriptor(regions)
                                     + ffsVolume(files, 0x1000)
                                     + splitBootPartition(bootPartition(std::vector<std::string>(1, "IBBL")), 0));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    REQUIRE(parser.getIndexesAddressDiffs().size() == 1);
    const UModelIndex table = firstItem(model, Types::DirectoryTable);
    REQUIRE(model.rowCount(table) == 2);
    const UModelIndex first = model.index(0, 0, table);
    const std::vector<REFERENCE_RECORD> references = referencesOf(model, first);
    REQUIRE(references.size() == 1);
    CHECK(references[0].encoding == ReferenceEncodings::BiosRegionAddress);
    CHECK(references[0].value == 0xFFFF9060);
    CHECK(references[0].notFound == 0);
    ReferenceTarget target;
    REQUIRE(resolveReference(&model, first, references[0], target));
    CHECK(model.type(target.item) == Types::File);
    CHECK(model.base(target.item) == 0x1048);
    CHECK(target.offset == 0x18);
    // One byte before the region
    const std::vector<REFERENCE_RECORD> outside = referencesOf(model, model.index(1, 0, table));
    REQUIRE(outside.size() == 1);
    CHECK(outside[0].notFound != 0);
}

TEST_CASE("An HP ROM layout table without a zero entry ends with its last whole entry, and says so")
{
    std::vector<std::string> files;
    files.push_back(hpLayoutFile(hpLayoutEntry(0x05, 0xFFFF0060, 0x10) + std::string(8, 'z')));
    const UByteArray image = toBytes(topVolume(files));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex layoutFile = model.index(0, 0, firstItem(model, Types::Volume));
    REQUIRE(model.rowCount(layoutFile) == 2);
    const UModelIndex table = model.index(0, 0, layoutFile);
    CHECK(model.subtype(table) == Subtypes::HpRomLayout);
    CHECK(model.bodySize(table) == 0x10);
    CHECK(model.tail(table).isEmpty());
    CHECK(model.rowCount(table) == 1);
    CHECK(model.type(model.index(1, 0, layoutFile)) == Types::Padding);
    CHECK(hasMessage(parser, "HP ROM layout table has no zero entry at its end"));
    CHECK(ParserInvariants(&model).verify(image).empty());
}

static UModelIndex itemNamed(const TreeModel & model, const UString & name,
                             const UModelIndex & index = UModelIndex())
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

TEST_CASE("A 16 MB AMD image with its only structure at 820000h is one ROM, not an 8 MB bank")
{
    // The directories lie in the second half, and an APCB entry names physical address FF100000h, in the first
    std::string bytes(0x1000000, '\xFF');
    bytes.replace(0x100000, 0x1000, std::string(0x1000, 'a'));
    std::string entry(24, '\0');
    entry[0] = (char)AMD_BIOS_APCB;
    put(entry, 4, 0x1000, 4);
    put(entry, 8, 0xFF100000, 8);
    put(entry, 16, 0xFFFFFFFFFFFFFFFFULL, 8);
    const std::string pspDirectory = amdDirectory(AMD_PSP_DIRECTORY_HEADER_SIGNATURE, std::vector<std::string>());
    const std::string biosDirectory = amdDirectory(AMD_BIOS_HEADER_SIGNATURE, std::vector<std::string>(1, entry));
    bytes.replace(0xC21000, pspDirectory.size(), pspDirectory);
    bytes.replace(0xC22000, biosDirectory.size(), biosDirectory);
    const UINT32 efs = 0x820000;
    put(bytes, efs, AMD_EMBEDDED_FIRMWARE_SIGNATURE, 4);
    put(bytes, efs + offsetof(AMD_EMBEDDED_FIRMWARE, PSP_Directory), 0xFFC21000, 4);
    put(bytes, efs + offsetof(AMD_EMBEDDED_FIRMWARE, BIOS1_Entry), 0xFFC22000, 4);
    const UByteArray image = toBytes(bytes);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(countItems(model, Types::Image) == 1);
    const UModelIndex apcb = itemNamed(model, UString("AMD Platform Configuration Block"));
    REQUIRE(apcb.isValid());
    CHECK(model.base(apcb) == 0x100000);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

// A 40 MB AMD image with its structure at 20000h, its PSP directory at 21000h and a BIOS directory at 22000h
// whose entries are flash offsets, with an APCB of 1000h bytes at the offset given
static std::string amdImageWithApcbAt(const UINT32 apcbOffset)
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

TEST_CASE("An AMD ROM over 32 MB is one ROM when its directories name flash offsets past 32 MB")
{
    const UByteArray image = toBytes(amdImageWithApcbAt(0x2100000));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(countItems(model, Types::Image) == 1);
    const UModelIndex apcb = itemNamed(model, UString("AMD Platform Configuration Block"));
    REQUIRE(apcb.isValid());
    CHECK(model.base(apcb) == 0x2100000);
    CHECK(ParserInvariants(&model).verify(image).empty());

    // Directories that stay in the first 32 MB keep it a bank of 32 MB, whatever the size of the file
    const UByteArray inside = toBytes(amdImageWithApcbAt(0x100000));
    TreeModel insideModel;
    FfsParser insideParser(&insideModel);
    REQUIRE(insideParser.parse(inside) == U_SUCCESS);
    CHECK(countItems(insideModel, Types::Image) == 2);
    CHECK(ParserInvariants(&insideModel).verify(inside).empty());
}

// An entry of a BIOS directory for a file of 1000h bytes at the location given, which can hold an address mode
static std::string amdBiosEntry(const UINT8 type, const UINT64 location)
{
    std::string entry(24, '\0');
    entry[0] = (char)type;
    put(entry, 4, 0x1000, 4);
    put(entry, 8, location, 8);
    put(entry, 16, 0xFFFFFFFFFFFFFFFFULL, 8);
    return entry;
}

TEST_CASE(
    "In a 32 MB AMD ROM, a physical address leads to the half of its directory, or past 4 GB to the upper one")
{
    // The directories leave the mode to their entries. The first level one, in the lower half, names the second
    // level one in the upper half by its flash offset, a file below 4 GB and one past it. The second level one
    // names a file below 4 GB, which is in the upper half with it
    std::string bytes(0x2000000, '\xFF');
    bytes.replace(0x100000, 0x1000, std::string(0x1000, 'a'));
    bytes.replace(0x1180000, 0x1000, std::string(0x1000, 'b'));
    bytes.replace(0x1200000, 0x1000, std::string(0x1000, 'c'));
    std::vector<std::string> entries;
    entries.push_back(amdBiosEntry(AMD_BIOS_APCB, 0xFF100000));
    entries.push_back(amdBiosEntry(AMD_BIOS_APCB_BK, 0x100180000ULL));
    entries.push_back(amdBiosEntry(AMD_BIOS_L2_PTR, (1ULL << 62) | 0x1022000));
    const std::string pspDirectory = amdDirectory(AMD_PSP_DIRECTORY_HEADER_SIGNATURE, std::vector<std::string>());
    const std::string first = amdDirectory(AMD_BIOS_HEADER_SIGNATURE, entries, 0x40000000);
    const std::string second =
        amdDirectory(AMD_BHDL2_HEADER_SIGNATURE,
                     std::vector<std::string>(1, amdBiosEntry(AMD_BIOS_PMUD, 0xFF200000)), 0x40000000);
    bytes.replace(0x21000, pspDirectory.size(), pspDirectory);
    bytes.replace(0x22000, first.size(), first);
    bytes.replace(0x1022000, second.size(), second);
    const UINT32 efs = AMD_EMBEDDED_FIRMWARE_OFFSET;
    put(bytes, efs, AMD_EMBEDDED_FIRMWARE_SIGNATURE, 4);
    put(bytes, efs + offsetof(AMD_EMBEDDED_FIRMWARE, PSP_Directory), 0xFF021000, 4);
    put(bytes, efs + offsetof(AMD_EMBEDDED_FIRMWARE, BIOS1_Entry), 0xFF022000, 4);
    const UByteArray image = toBytes(bytes);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(countItems(model, Types::Image) == 1);

    const UModelIndex lower = itemNamed(model, UString("AMD Platform Configuration Block"));
    REQUIRE(lower.isValid());
    CHECK(model.base(lower) == 0x100000);
    const UModelIndex pastFourGb = itemNamed(model, UString("APCB backup"));
    REQUIRE(pastFourGb.isValid());
    CHECK(model.base(pastFourGb) == 0x1180000);
    const UModelIndex upper = itemNamed(model, UString("PMU data"));
    REQUIRE(upper.isValid());
    CHECK(model.base(upper) == 0x1200000);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("In an AMD image, HP's ROM layout addresses are those the PSP reads the flash at")
{
    // A 256 KB AMD image at FFFC0000h with its PSP directory at 21000h, and a volume at 30000h holding the layout
    // file, whose entry names the directory. The image has no VTF, so no address mapping
    std::string bytes(0x40000, '\xFF');
    placeAmdDirectories(bytes, std::vector<std::string>());
    const std::string volume = ffsVolume(std::vector<std::string>(
        1, hpLayoutFile(hpLayoutEntry(0x05, 0xFFFE1000, 0x1000) + std::string(16, '\0'))));
    bytes.replace(0x30000, volume.size(), volume);
    const UByteArray image = toBytes(bytes);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex layoutFile = firstItem(model, Types::File);
    REQUIRE(model.rowCount(layoutFile) == 1);
    const UModelIndex entry = model.index(0, 0, model.index(0, 0, layoutFile));
    const std::vector<REFERENCE_RECORD> references = referencesOf(model, entry);
    REQUIRE(references.size() == 1);
    CHECK(references[0].encoding == ReferenceEncodings::AmdPhysicalAddress);
    CHECK(references[0].value == 0xFFFE1000);
    CHECK(references[0].notFound == 0);
    ReferenceTarget target;
    REQUIRE(resolveReference(&model, entry, references[0], target));
    CHECK(model.base(target.item) + target.offset == 0x21000);
    CHECK(model.type(target.item) == Types::DirectoryTable);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("A directory no table of an AMD image names is parsed when it is aligned and its checksum is valid")
{
    const UINT32 imageAddress = 0xFFFC0000;
    const std::string directory = amdDirectory(
        AMD_PSP_DIRECTORY_HEADER_SIGNATURE,
        std::vector<std::string>(1, pspEntry(AMD_FW_PSP_SMU_FIRMWARE, 0x800, imageAddress + 0x2C000)));
    const struct {
        UINT32 offset;
        bool validChecksum;
        bool inVolume;
        bool found;
    } cases[] = { { 0x2A000, true, false, true },
                  { 0x2A000, false, false, false },
                  { 0x2A100, true, false, false },
                  { 0x2A000, true, true, false } };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string bytes(0x40000, '\xFF');
        placeAmdDirectories(bytes, std::vector<std::string>());
        if (cases[i].inVolume) {
            const std::string volume = ffsVolume(
                std::vector<std::string>(1, ffsFile(0x53, EFI_FV_FILETYPE_RAW, std::string(0x3000, 'x'))));
            bytes.replace(0x29000, volume.size(), volume);
        }
        bytes.replace(0x2C000, 0x800, std::string(0x800, 'p'));
        bytes.replace(cases[i].offset, directory.size(), directory);
        if (!cases[i].validChecksum)
            bytes[cases[i].offset + 4] ^= 1;
        const UByteArray image = toBytes(bytes);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(countItems(model, Types::PspFile) == (cases[i].found ? 1 : 0));
        const UModelIndex found = model.findByBase(cases[i].offset);
        CHECK((model.type(found) == Types::DirectoryTable) == cases[i].found);
        CHECK(messageCount(parser, "PSP directory table at offset 2A000h, which no other table names")
              == (cases[i].found ? 1 : 0));
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("An AMD directory whose region overlaps another one is shown without a region")
{
    // The BIOS directory's region goes up to 2A000h, the region of the PSP directory at 28000h up to 2C000h
    const UINT32 imageAddress = 0xFFFC0000;
    std::string bytes(0x40000, '\xFF');
    placeAmdDirectories(bytes, std::vector<std::string>(), 0x20000008);
    const std::string directory = amdDirectory(
        AMD_PSP_DIRECTORY_HEADER_SIGNATURE,
        std::vector<std::string>(1, pspEntry(AMD_FW_PSP_SMU_FIRMWARE, 0x800, imageAddress + 0x29000)), 0x20000004);
    bytes.replace(0x28000, directory.size(), directory);
    bytes.replace(0x29000, 0x800, std::string(0x800, 'p'));
    const UByteArray image = toBytes(bytes);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(messageCount(parser, "PSP directory region at offset 28000h overlaps BIOS directory region, skipped")
          == 1);
    const UModelIndex table = model.findByBase(0x28000);
    CHECK(model.type(table) == Types::DirectoryTable);
    CHECK(model.base(table) == 0x28000);
    CHECK(model.type(model.parent(table)) == Types::DirectoryRegion);
    const UModelIndex file = itemNamed(model, UString("SMU firmware"));
    REQUIRE(file.isValid());
    CHECK(model.base(file) == 0x29000);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("The directories of every firmware entry table of an AMD ROM come before the files of the first one")
{
    // The first table's BIOS directory calls everything from A00000h on the BIOS binary, the second table's
    // directories lie in there
    const UINT32 imageAddress = 0xFF000000;
    std::string bytes(0x1000000, '\xFF');
    std::string entry(24, '\0');
    entry[0] = (char)AMD_BIOS_BIN;
    put(entry, 2, 0x0001, 2); // reset image
    put(entry, 4, 0x600000, 4);
    put(entry, 8, imageAddress + 0xA00000, 8);
    put(entry, 16, 0x9D00000, 8);
    bytes.replace(0xFFFFF0, 3, "\x90\x90\xE9");
    const std::string psp = amdDirectory(AMD_PSP_DIRECTORY_HEADER_SIGNATURE, std::vector<std::string>());
    const std::string bios = amdDirectory(AMD_BIOS_HEADER_SIGNATURE, std::vector<std::string>(1, entry));
    const std::string secondPsp = amdDirectory(
        AMD_PSP_DIRECTORY_HEADER_SIGNATURE,
        std::vector<std::string>(1, pspEntry(AMD_FW_PSP_SMU_FIRMWARE, 0x800, imageAddress + 0xC02000)));
    bytes.replace(0x21000, psp.size(), psp);
    bytes.replace(0x22000, bios.size(), bios);
    bytes.replace(0xC00000, secondPsp.size(), secondPsp);
    bytes.replace(0xC02000, 0x800, std::string(0x800, 'p'));
    const UINT32 tables[] = { AMD_EMBEDDED_FIRMWARE_OFFSET, 0x820000 };
    const UINT32 directories[] = { 0x21000, 0xC00000 };
    for (int i = 0; i < 2; i++) {
        put(bytes, tables[i], AMD_EMBEDDED_FIRMWARE_SIGNATURE, 4);
        put(bytes, tables[i] + offsetof(AMD_EMBEDDED_FIRMWARE, PSP_Directory), imageAddress + directories[i], 4);
    }
    put(bytes, tables[0] + offsetof(AMD_EMBEDDED_FIRMWARE, BIOS1_Entry), imageAddress + 0x22000, 4);
    const UByteArray image = toBytes(bytes);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex found = model.findByBase(0xC00000);
    CHECK(model.type(found) == Types::DirectoryTable);
    CHECK(model.text(found) == UString("FET PSP"));
    CHECK(itemNamed(model, UString("SMU firmware")).isValid());
    CHECK(messageCount(parser, "directory table at offset C00000h is inside") == 0);
    UINT32 entryTables = 0;
    for (int i = 0; i < 2; i++)
        entryTables += model.name(model.findByBase(tables[i])) == UString("Firmware entry table") ? 1 : 0;
    CHECK(entryTables == 2);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

// A 256 KB AMD image at FFFC0000h whose structure names a PSP directory at 21000h and a BIOS directory at 22000h,
// with copies of both at 24000h and 25000h. A volume at 30000h holds HP's ROM layout file, naming the region at
// 21000h and one at 24000h of the given size
static std::string amdImageWithHpCopy(const UINT32 copySize)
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

// The directory table item at the base, if there is one
static UModelIndex directoryTableAt(const TreeModel & model, const UINT32 base)
{
    const UModelIndex found = model.findByBase(base);
    if (found.isValid() && model.base(found) == base && model.type(found) == Types::DirectoryTable)
        return found;
    return UModelIndex();
}

TEST_CASE("A directory the firmware entry table and another table name has a line of its own for each")
{
    std::string bytes(0x40000, '\xFF');
    placeAmdDirectories(bytes, std::vector<std::string>());
    std::string combo(sizeof(AMD_PSP_COMBO_DIRECTORY_HEADER) + sizeof(AMD_PSP_COMBO_ENTRY), '\0');
    put(combo, 0, AMD_PSP_COMBO_DIRECTORY_HEADER_SIGNATURE, 4);
    put(combo, offsetof(AMD_PSP_COMBO_DIRECTORY_HEADER, NumEntries), 1, 4);
    put(combo, sizeof(AMD_PSP_COMBO_DIRECTORY_HEADER) + offsetof(AMD_PSP_COMBO_ENTRY, L2Address), 0xFFFE1000, 4);
    put(combo, 4, fletcher32(combo.substr(8)), 4);
    bytes.replace(0x2A000, combo.size(), combo);
    const UByteArray image = toBytes(bytes);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex directory = directoryTableAt(model, 0x21000);
    REQUIRE(directory.isValid());
    CHECK(str(model.info(directory))
              .find("\nFET pointer: PSP\nParent: PSP Combo directory table (entry 1), base: 2A000h")
          != std::string::npos);
}

TEST_CASE("The directories of an AMD structure are parsed in the copy HP's ROM layout names of their region")
{
    const UByteArray image = toBytes(amdImageWithHpCopy(0x2000));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    REQUIRE(directoryTableAt(model, 0x21000).isValid());
    const UModelIndex pspCopy = directoryTableAt(model, 0x24000);
    const UModelIndex biosCopy = directoryTableAt(model, 0x25000);
    REQUIRE(pspCopy.isValid());
    REQUIRE(biosCopy.isValid());
    CHECK(str(model.text(pspCopy)) == "Copy of FET PSP");
    CHECK(str(model.text(biosCopy)) == "Copy of FET BIOS1");
    CHECK(hasMessage(parser, "copy of the PSP directory table at offset 21000h at offset 24000h"));
    CHECK_FALSE(hasMessage(parser, "checksum is invalid"));
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("A directory is a copy of another one only in a region of the same size, with a valid checksum")
{
    // A region of another size names no copy, so the directories in it are ones no table names
    {
        const UByteArray image = toBytes(amdImageWithHpCopy(0x3000));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex directory = directoryTableAt(model, 0x24000);
        REQUIRE(directory.isValid());
        CHECK(model.text(directory).isEmpty());
        CHECK(directoryTableAt(model, 0x25000).isValid());
        CHECK(messageCount(parser, ", which no other table names") == 2);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
    // A copy whose checksum is wrong isn't one
    {
        std::string bytes = amdImageWithHpCopy(0x2000);
        bytes[0x25004] = (char)(bytes[0x25004] ^ 1);
        const UByteArray image = toBytes(bytes);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(directoryTableAt(model, 0x24000).isValid());
        CHECK_FALSE(directoryTableAt(model, 0x25000).isValid());
        CHECK_FALSE(hasMessage(parser, "checksum is invalid"));
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("A file of the HP ROM layout GUID without the table's signature is parsed as other raw files are")
{
    std::vector<std::string> files;
    files.push_back(hpLayoutFile(hpLayoutEntry(0x05, 0xFFFF0060, 0x10), "$HPROMLAYOUTPEI"));
    const UByteArray image = toBytes(topVolume(files));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex layoutFile = model.index(0, 0, firstItem(model, Types::Volume));
    CHECK(model.text(layoutFile).isEmpty());
    CHECK(countItems(model, Types::DirectoryTable) == 0);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("A raw file holding a TE image keeps its file facts beside the TE facts")
{
    std::string te(40, '\0');
    put(te, 0, 0x5A56, 2);
    put(te, 2, 0x8664, 2);
    te[4] = 1;
    te[5] = 0x0B;
    put(te, 6, 0x200, 2);
    put(te, 8, 0x1000, 4);
    put(te, 12, 0x1000, 4);
    put(te, 16, 0xFFF00000, 8);
    std::vector<std::string> files;
    files.push_back(ffsFile(0x31, EFI_FV_FILETYPE_RAW, te + std::string(32, 'c')));
    files.push_back(ffsFile(0x32, EFI_FV_FILETYPE_RAW, std::string(32, '\x11')));
    const UByteArray image = toBytes(ffsVolume(files));

    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex volume = firstItem(model, Types::Volume);
    REQUIRE(model.rowCount(volume) >= 2);
    const UModelIndex teFile = model.index(0, 0, volume);
    const UModelIndex plainFile = model.index(1, 0, volume);

    FILE_RECORD fileRecord;
    REQUIRE(model.record(teFile, fileRecord));
    CHECK(fileRecord.guid.Data1 == 0x31313131);
    TE_IMAGE_SECTION_RECORD teRecord;
    REQUIRE(model.record(teFile, teRecord));
    CHECK(teRecord.originalImageBase == 0xFFF00000);
    // A raw file whose body is no TE image keeps no TE record from the probe
    CHECK(model.records(plainFile).size() == 1);
    CHECK(model.records(plainFile, RecordKinds::File).size() == 1);
}

TEST_CASE("A volume cut short by the end of the image holds one cut record")
{
    const std::string volume = ffsVolume(std::vector<std::string>(
        1, ffsFile(0x41, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, std::string(16, 'r')))));
    const UByteArray image = toBytes(volume.substr(0, volume.size() - 0x20));

    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex volumeIndex = firstItem(model, Types::Volume);
    REQUIRE(volumeIndex.isValid());
    CHECK(model.records(volumeIndex, RecordKinds::VolumeCut).size() == 1);
    VOLUME_CUT_RECORD cutRecord;
    REQUIRE(model.record(volumeIndex, cutRecord));
    CHECK(cutRecord.cutSize == 0x20);
}

// An NVRAM volume of 2000h bytes holding at 100h a volume of 1000h bytes with one file, whose header gives the
// length given
static std::string volumeInNvramVolume(const UINT64 innerLength)
{
    std::string inner =
        ffsVolume(std::vector<std::string>(1, ffsFile(0x41, EFI_FV_FILETYPE_RAW, std::string(16, 'r'))), 0x1000);
    put(inner, 0x20, innerLength, 8);
    put(inner, 0x32, 0, 2);
    UINT16 sum = 0;
    for (size_t i = 0; i < 0x48; i += 2)
        sum = (UINT16)(sum + (UINT8)inner[i] + ((UINT8)inner[i + 1] << 8));
    put(inner, 0x32, (UINT16)(0x10000 - sum), 2);
    return volumeWithDataAt100h(std::string(NVRAM_MAIN_STORE_VOLUME_GUID.constData(), 16), inner);
}

static UINT32 itemSize(const TreeModel & model, const UModelIndex & index)
{
    return (UINT32)(model.header(index).size() + model.body(index).size() + model.tail(index).size());
}

// A stored DVAR entry: all but the GUID, the characters of a name and the data are kept inverted. The name is a
// string, or an ID of one byte given as the string
static std::string dvarEntry(const UINT8 flags, const UINT8 type, const UINT8 namespaceId,
                             const std::string & guid, const std::string & name, const std::string & data)
{
    const UINT8 fields[] = { DVAR_ENTRY_STATE_STORED, flags, type, 7, namespaceId };
    std::string entry;
    for (size_t i = 0; i < sizeof(fields); i++)
        entry += (char)(0xFF - fields[i]);
    entry += guid;
    if (flags & DVAR_ENTRY_FLAG_NAME_STRING)
        entry += (char)(0xFF - name.size()) + name;
    else
        entry += (char)(0xFF - (UINT8)name[0]);
    entry += (char)(0xFF - (UINT8)data.size());
    if (type == DVAR_ENTRY_TYPE_DATA_SIZE_16)
        entry += (char)(0xFF - (UINT8)(data.size() >> 8));
    return entry + data;
}

TEST_CASE("DVAR entries hold their name as an ID or a string, and a string one can have a 16-bit data size")
{
    const std::string guid(16, 'N');
    std::string dvar = std::string("DVAR") + std::string(4, '\0') + std::string(1, '\xFE');
    dvar += dvarEntry(DVAR_ENTRY_FLAG_NAME_STRING + DVAR_ENTRY_FLAG_NAMESPACE_GUID, 0, 2, guid, "TimeZone", "abc");
    dvar += dvarEntry(DVAR_ENTRY_FLAG_NAME_STRING, 0, 2, std::string(), "Timeout", "de");
    dvar += dvarEntry(DVAR_ENTRY_FLAG_NAME_STRING, DVAR_ENTRY_TYPE_DATA_SIZE_16, 2, std::string(), "Boot0000",
                      std::string(0x123, 'f'));
    dvar += dvarEntry(DVAR_ENTRY_FLAG_NAME_STRING, 0, 3, std::string(), "Orphan", "g");
    dvar += dvarEntry(DVAR_ENTRY_FLAG_NAME_ID, 0, 2, std::string(), "\x15", "h");
    dvar += std::string(0x300 - dvar.size(), '\xFF');
    put(dvar, 4, 0xFFFFFFFF - 0x300, 4);
    const UByteArray image = toBytes(ffsVolume(
        std::vector<std::string>(1,
                                 ffsFileWithGuid(std::string(NVRAM_NVAR_STORE_FILE_GUID.constData(), 16),
                                                 EFI_FV_FILETYPE_RAW, std::string(0x100, '\xFF') + dvar))));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex store = firstItem(model, Types::DellDvarStore);
    REQUIRE(model.rowCount(store) == 6);
    const struct {
        UINT8 subtype;
        const char* text;
        int headerSize;
        int bodySize;
    } expected[] = {
        { Subtypes::NamespaceGuidDvarEntry, "TimeZone", 5 + 16 + 9 + 1, 3 },
        { Subtypes::NameStringDvarEntry, "Timeout", 5 + 8 + 1, 2 },
        { Subtypes::NameStringDvarEntry, "Boot0000", 5 + 9 + 2, 0x123 },
        { Subtypes::NameStringDvarEntry, "", 5 + 7 + 1, 1 },
        { Subtypes::NameIdDvarEntry, "15", 5 + 1 + 1, 1 },
    };
    for (int i = 0; i < 5; i++) {
        CAPTURE(i);
        const UModelIndex entry = model.index(i, 0, store);
        CHECK(model.subtype(entry) == expected[i].subtype);
        CHECK(str(model.text(entry)) == expected[i].text);
        CHECK(model.header(entry).size() == expected[i].headerSize);
        CHECK(model.body(entry).size() == expected[i].bodySize);
        CHECK(str(model.name(entry)) == (i == 3 ? "Invalid" : "4E4E4E4E-4E4E-4E4E-4E4E-4E4E4E4E4E4E"));
    }
    CHECK(str(model.info(model.index(0, 0, store))).find("Name: TimeZone\n") != std::string::npos);
    CHECK(model.type(model.index(5, 0, store)) == Types::FreeSpace);
    CHECK_FALSE(hasMessage(parser, "DVAR entry with unknown"));
    CHECK(messageCount(parser, "variable with invalid namespace GUID") == 1);

    // Labels are words, whatever the fields are called in the structures
    const std::string guidInfo = str(model.info(model.index(0, 0, store)));
    CHECK(guidInfo.find("Namespace ID: 2h\n") != std::string::npos);
    CHECK(guidInfo.find("Namespace GUID: 4E4E4E4E-4E4E-4E4E-4E4E-4E4E4E4E4E4E") != std::string::npos);
    CHECK(str(model.info(model.index(4, 0, store))).find("Name ID: 15h\n") != std::string::npos);
    const std::string volumeInfo = str(model.info(firstItem(model, Types::Volume)));
    CHECK(volumeInfo.find("Zero vector:\n") != std::string::npos);
    CHECK(volumeInfo.find("File system GUID: 8C8CE578-8A3D-4F1C-9935-896185C32DD3") != std::string::npos);
    CHECK(volumeInfo.find("Number of blocks: 1h (1), valid") != std::string::npos);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

// A record of an NSDB store for a SKU and a set of defaults, padded to 8 bytes
static std::string nsdbRecord(const UINT64 skuId, const UINT16 defaultId, const std::string & data)
{
    std::string record(0x18, '\0');
    put(record, 0, record.size() + data.size(), 4);
    put(record, 4, 0x14, 1);
    put(record, 8, skuId, 8);
    put(record, 16, defaultId, 2);
    record += data;
    return record + std::string((8 - record.size() % 8) % 8, '\0');
}

static std::string nsdbStore(const std::string & records)
{
    std::string header("NSDB" + std::string(12, '\0'));
    put(header, 4, header.size() + records.size(), 4);
    put(header, 8, header.size() + records.size(), 4);
    return header + records;
}

// A change an NSDB record makes to the default settings: an offset in the first record's store and a byte
static std::string nsdbChange(const UINT32 offset, const UINT8 value)
{
    std::string change(4, '\0');
    put(change, 0, offset, 3);
    put(change, 3, value, 1);
    return change;
}

// The default settings of an NSDB store: a variable store of one variable with 5 bytes of data, at 42h for "Ab"
static std::string nsdbSettings(const std::string & name = "Ab")
{
    std::string wideName;
    for (size_t i = 0; i <= name.size(); i++)
        wideName += std::string(1, i < name.size() ? name[i] : '\0') + std::string(1, '\0');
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

static UByteArray nsdbImage(const std::string & body)
{
    return toBytes(ffsVolume(std::vector<std::string>(1, ffsFile(0x51, EFI_FV_FILETYPE_RAW, body))));
}

TEST_CASE("An NSDB store shows its records, the variables of the first and the changes of the others")
{
    const std::string records = nsdbRecord(0, 0, nsdbSettings())
        + nsdbRecord(1, 0, std::string())
        + nsdbRecord(0x10280030, 1, nsdbChange(0x43, 0x7F));
    // The store fills a raw file, or lies behind other data
    const std::string before[] = { std::string(), std::string(0x20, 'x') };
    for (int i = 0; i < 2; i++) {
        CAPTURE(i);
        const UByteArray image = nsdbImage(before[i] + nsdbStore(records));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex store = firstItem(model, Types::DirectoryTable);
        REQUIRE(store.isValid());
        CHECK(model.subtype(store) == Subtypes::NsdbStore);
        CHECK(str(model.name(store)) == "NSDB store");
        CHECK(model.headerSize(store) == 0x10);
        CHECK(str(model.info(store)).find("Records: 3") != std::string::npos);
        // The file is found by its GUID, so the store fixes neither it nor the volume in place
        CHECK_FALSE(model.fixed(store));
        CHECK_FALSE(model.fixed(model.index(0, 0, store)));
        CHECK_FALSE(model.fixed(firstItem(model, Types::File)));
        CHECK_FALSE(model.fixed(firstItem(model, Types::Volume)));
        REQUIRE(model.rowCount(store) == 3);

        const UModelIndex settings = model.index(0, 0, store);
        CHECK(model.type(settings) == Types::DirectoryTableEntry);
        CHECK(model.subtype(settings) == Subtypes::NsdbStore);
        CHECK(str(model.name(settings)) == "SKU 0h, default 0h");
        CHECK(model.headerSize(settings) == 0x18);
        REQUIRE(model.rowCount(settings) == 1);
        const UModelIndex variables = model.index(0, 0, settings);
        CHECK(model.type(variables) == Types::Vss2Store);
        REQUIRE(model.rowCount(variables) == 1);
        CHECK(str(model.text(model.index(0, 0, variables))) == "Ab");

        const UModelIndex same = model.index(1, 0, store);
        CHECK(str(model.name(same)) == "SKU 1h, default 0h");
        CHECK(str(model.info(same)).find("Changes: 0") != std::string::npos);
        const UModelIndex changed = model.index(2, 0, store);
        CHECK(str(model.name(changed)) == "SKU 10280030h, default 1h");
        CHECK(str(model.info(changed)).find("Changes: 1\n43h: 7Fh (Ab, offset 1h)") != std::string::npos);
        CHECK_FALSE(hasMessage(parser, "NSDB"));
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("An NSDB store outside of files is fixed at its place in the image")
{
    const UByteArray image =
        toBytes(nsdbStore(nsdbRecord(0, 0, nsdbSettings())) + ffsVolume(std::vector<std::string>()));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex store = firstItem(model, Types::DirectoryTable);
    REQUIRE(store.isValid());
    CHECK(model.fixed(store));
    CHECK(model.fixed(model.index(0, 0, store)));
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("The changes of an NSDB record repeat only the start of a long variable name")
{
    const std::string name(100, 'A');
    const UINT32 dataOffset = 0x1C + 0x20 + 2 * ((UINT32)name.size() + 1);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(nsdbImage(nsdbStore(nsdbRecord(0, 0, nsdbSettings(name))
                                             + nsdbRecord(1, 0, nsdbChange(dataOffset + 4, 0x7F)))))
            == U_SUCCESS);
    const UModelIndex store = firstItem(model, Types::DirectoryTable);
    REQUIRE(model.rowCount(store) == 2);
    CHECK(str(model.info(model.index(1, 0, store))).find("7Fh (" + std::string(64, 'A') + "..., offset 4h)")
          != std::string::npos);
}

TEST_CASE("An NSDB record that doesn't fit ends the records, and the rest of the store is padding")
{
    std::string damaged = nsdbRecord(1, 0, nsdbChange(0x43, 0x7F));
    SUBCASE("Longer than the store")
    {
        put(damaged, 0, 0x1000, 4);
    }
    SUBCASE("Shorter than its header")
    {
        put(damaged, 0, 0x10, 4);
    }
    SUBCASE("Of an unknown header size")
    {
        put(damaged, 4, 0x24, 1);
    }
    SUBCASE("With a change cut short")
    {
        put(damaged, 0, 0x1B, 4);
    }
    const UByteArray image = nsdbImage(nsdbStore(nsdbRecord(0, 0, nsdbSettings()) + damaged));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex store = firstItem(model, Types::DirectoryTable);
    REQUIRE(store.isValid());
    REQUIRE(model.rowCount(store) == 2);
    CHECK(model.type(model.index(1, 0, store)) == Types::Padding);
    CHECK(messageCount(parser, "NSDB record at") == 1);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE(
    "The NSDB signature is a store only with two equal sizes that fit and a variable store in its first record")
{
    const std::string good = nsdbStore(nsdbRecord(0, 0, nsdbSettings()));
    std::string bad = good;
    SUBCASE("Another second size")
    {
        put(bad, 8, good.size() + 8, 4);
    }
    SUBCASE("Sizes past the end")
    {
        put(bad, 4, good.size() + 0x1000, 4);
        put(bad, 8, good.size() + 0x1000, 4);
    }
    SUBCASE("No variable store")
    {
        bad.replace(0x28, 16, std::string(16, 'x'));
    }
    SUBCASE("A variable store of another size")
    {
        put(bad, 0x38, 0x1000, 4);
    }
    SUBCASE("The signature alone")
    {
        bad = "NSDB";
    }
    const UByteArray image = nsdbImage(std::string(0x20, 'x') + bad);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(countItems(model, Types::DirectoryTable) == 0);
    CHECK_FALSE(hasMessage(parser, "NSDB"));
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("A file of the NVAR store GUID that holds a DVAR store after erased bytes is parsed as a raw file")
{
    // A DVAR store of 100h bytes without entries: its size and flags are kept inverted
    std::string dvar = std::string("DVAR") + std::string(4, '\0') + std::string(0xF8, '\xFF');
    put(dvar, 4, 0xFFFFFFFF - 0x100, 4);
    std::vector<std::string> files(1,
                                   ffsFileWithGuid(std::string(NVRAM_NVAR_STORE_FILE_GUID.constData(), 16),
                                                   EFI_FV_FILETYPE_RAW, std::string(0x100, '\xFF') + dvar));
    const UByteArray image = toBytes(ffsVolume(files));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(countItems(model, Types::DellDvarStore) == 1);
    CHECK_FALSE(hasMessage(parser, "can't be parsed as NVAR variable store"));
    CHECK(ParserInvariants(&model).verify(image).empty());

    // An erased store is still an empty NVAR store
    std::vector<std::string> empty(1,
                                   ffsFileWithGuid(std::string(NVRAM_NVAR_STORE_FILE_GUID.constData(), 16),
                                                   EFI_FV_FILETYPE_RAW, std::string(0x200, '\xFF')));
    TreeModel emptyModel;
    FfsParser emptyParser(&emptyModel);
    REQUIRE(emptyParser.parse(toBytes(ffsVolume(empty))) == U_SUCCESS);
    const UModelIndex store = firstItem(emptyModel, Types::File);
    REQUIRE(store.isValid());
    CHECK(emptyModel.text(store) == UString("NVAR store"));
    CHECK_FALSE(hasMessage(emptyParser, "NVAR"));
}

TEST_CASE("With the NVRAM, ME and FIT parsers off, their data and raw files stay whole")
{
    // A raw file with a DVAR store, one with a volume, the FIT, and behind the top volume another DVAR store
    std::string dvar = std::string("DVAR") + std::string(4, '\0') + std::string(0xF8, '\xFF');
    put(dvar, 4, 0xFFFFFFFF - 0x100, 4);
    std::vector<std::pair<UINT64, UINT8>> entries;
    entries.push_back(std::make_pair(topAddress(0x10000, 0x60), (UINT8)INTEL_FIT_TYPE_BIOS_STARTUP_MODULE));
    std::vector<std::string> files;
    files.push_back(ffsFile(0x41, EFI_FV_FILETYPE_RAW, dvar));
    files.push_back(ffsFile(0x42, EFI_FV_FILETYPE_RAW, ffsVolume(std::vector<std::string>(), 0x1000)));
    const size_t fitOffset = 0x48 + files[0].size() + files[1].size() + 0x18;
    files.push_back(ffsFile(0x46, EFI_FV_FILETYPE_RAW, fitTable(entries)));
    const UByteArray image = toBytes(std::string(0x100, '\xFF')
                                     + dvar
                                     + std::string(0xE00, '\xFF')
                                     + topVolume(files, topAddress(0x10000, fitOffset)));
    // The ME region of the other image holds nothing the parser knows, and isn't empty
    std::string meBytes = intelImage(false);
    meBytes[0x1FFF] = '\0';
    const UByteArray meImage = toBytes(meBytes);
    for (int enabled = 0; enabled < 2; enabled++) {
        CAPTURE(enabled);
        TreeModel model;
        FfsParser parser(&model);
        parser.setNvramMeFitParsing(enabled != 0);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK(countItems(model, Types::DellDvarStore) == (enabled ? 2 : 0));
        CHECK(countItems(model, Types::Volume) == (enabled ? 2 : 1));
        CHECK(parser.getFitTable().empty() == !enabled);

        TreeModel meModel;
        FfsParser meParser(&meModel);
        meParser.setNvramMeFitParsing(enabled != 0);
        REQUIRE(meParser.parse(meImage) == U_SUCCESS);
        CHECK(ParserInvariants(&meModel).verify(meImage).empty());
        CHECK(hasMessage(meParser, "unknown ME region format") == (enabled != 0));
    }
}

TEST_CASE("A volume in an NVRAM volume takes the length its header gives")
{
    const UByteArray image = toBytes(volumeInNvramVolume(0x1000));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex nvram = firstOfSubtype(model, Types::Volume, Subtypes::NvramVolume);
    REQUIRE(nvram.isValid());
    const UModelIndex inner = firstOfSubtype(model, Types::Volume, Subtypes::Ffs2Volume, nvram);
    REQUIRE(inner.isValid());
    CHECK(itemSize(model, inner) == 0x1000);
    CHECK(countItems(model, Types::File, inner) == 1);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("A volume running past the end of an NVRAM volume is parsed as far as it goes, and says so")
{
    // Data in the part that is there doesn't change that
    std::string data = volumeInNvramVolume(0x4000);
    data.replace(0x1FF0, 0x10, std::string(0x10, 'z'));
    const UByteArray image = toBytes(data);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex nvram = firstOfSubtype(model, Types::Volume, Subtypes::NvramVolume);
    REQUIRE(nvram.isValid());
    const UModelIndex inner = firstOfSubtype(model, Types::Volume, Subtypes::Ffs2Volume, nvram);
    REQUIRE(inner.isValid());
    CHECK(itemSize(model, inner) == 0x1F00);
    CHECK(countItems(model, Types::File, inner) == 1);
    VOLUME_CUT_RECORD cutRecord;
    REQUIRE(model.record(inner, cutRecord));
    CHECK(cutRecord.cutSize == 0x2100);
    CHECK(hasMessage(parser,
                     "volume size stored in header 4000h is cut short by 2100h bytes at the end of the data"));
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("A volume records the GUIDs its pad files use, with their counts")
{
    std::vector<std::string> files;
    files.push_back(ffsFile(0x22, EFI_FV_FILETYPE_PAD, std::string()));
    files.push_back(ffsFile(0x33, EFI_FV_FILETYPE_RAW, std::string(8, 'r')));
    files.push_back(ffsFile(0x11, EFI_FV_FILETYPE_PAD, std::string()));
    files.push_back(ffsFile(0x22, EFI_FV_FILETYPE_PAD, std::string()));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(ffsVolume(files))) == U_SUCCESS);
    const std::vector<ItemRecord> pads = model.records(firstItem(model, Types::Volume), RecordKinds::PadFileGuid);
    REQUIRE(pads.size() == 2);
    PAD_FILE_GUID_RECORD first, second;
    REQUIRE(ByteReader(pads[0].data).read(0, first));
    REQUIRE(ByteReader(pads[1].data).read(0, second));
    CHECK(first.guid.Data1 == 0x22222222);
    CHECK(first.count == 2);
    CHECK(second.guid.Data1 == 0x11111111);
    CHECK(second.count == 1);

    TreeModel plainModel;
    FfsParser plainParser(&plainModel);
    const UByteArray plain = toBytes(ffsVolume(std::vector<std::string>(1, files[1])));
    REQUIRE(plainParser.parse(plain) == U_SUCCESS);
    CHECK(plainModel.records(firstItem(plainModel, Types::Volume), RecordKinds::PadFileGuid).empty());
}

TEST_CASE("A volume with more pad file GUIDs than it keeps records the first ones in order and says so")
{
    std::vector<std::string> files;
    for (UINT32 i = 0; i < MAX_PAD_FILE_GUID_RECORDS + 10; i++) {
        std::string guid(16, '\x5A');
        put(guid, 0, i, 4);
        files.push_back(ffsFileWithGuid(guid, EFI_FV_FILETYPE_PAD, std::string()));
    }
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(ffsVolume(files))) == U_SUCCESS);
    const std::vector<ItemRecord> kept = model.records(firstItem(model, Types::Volume), RecordKinds::PadFileGuid);
    REQUIRE(kept.size() == MAX_PAD_FILE_GUID_RECORDS);
    for (size_t i = 0; i < kept.size(); i++) {
        PAD_FILE_GUID_RECORD padFileGuidRecord;
        REQUIRE(ByteReader(kept[i].data).read(0, padFileGuidRecord));
        CHECK(padFileGuidRecord.guid.Data1 == (UINT32)i);
        CHECK(padFileGuidRecord.count == 1);
    }
    CHECK(hasMessage(parser, "pad file GUIDs"));
}

TEST_CASE("A file whose last section is padded to 4 bytes says so")
{
    const std::string fiveBytes = ffsSection(EFI_SECTION_RAW, std::string(1, 'p'));
    std::vector<std::string> files;
    files.push_back(ffsFile(0x51, EFI_FV_FILETYPE_FREEFORM, fiveBytes + std::string(3, '\0')));
    files.push_back(ffsFile(0x52, EFI_FV_FILETYPE_FREEFORM, fiveBytes));
    files.push_back(ffsFile(0x53, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, std::string(4, 'q'))));
    files.push_back(ffsFile(0x54, EFI_FV_FILETYPE_FREEFORM, fiveBytes + std::string(2, '\0')));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(ffsVolume(files))) == U_SUCCESS);
    const UModelIndex volume = firstItem(model, Types::Volume);
    REQUIRE(model.rowCount(volume) >= 4);

    const UModelIndex padded = model.index(0, 0, volume);
    CHECK(model.records(padded, RecordKinds::LastSectionPadding).size() == 1);
    LAST_SECTION_PADDING_RECORD padding = { };
    REQUIRE(model.record(padded, padding));
    CHECK(padding.alignment == 4);
    // A last section that ends its file, or ends on a 4-byte boundary, shows nothing about padding
    CHECK(model.records(model.index(1, 0, volume), RecordKinds::LastSectionPadding).empty());
    CHECK(model.records(model.index(2, 0, volume), RecordKinds::LastSectionPadding).empty());
    // Bytes after the last section that the end of the file cuts short of a 4-byte boundary aren't that padding
    CHECK(model.records(model.index(3, 0, volume), RecordKinds::LastSectionPadding).empty());
}

TEST_CASE("The brute-force search finds a volume inside an unknown section, and only with the mode on")
{
    // Section type 30h is unknown, so the section is a leaf the normal parse leaves alone
    const std::string inner = ffsVolume(std::vector<std::string>(
        1, ffsFile(0x22, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, std::string(64, 'x')))));
    const UByteArray image = toBytes(ffsVolume(std::vector<std::string>(
        1, ffsFile(0x11, EFI_FV_FILETYPE_FREEFORM, ffsSection(0x30, std::string(16, 'j') + inner)))));

    TreeModel normalModel;
    FfsParser normal(&normalModel);
    REQUIRE(normal.parse(image) == U_SUCCESS);
    CHECK(countItems(normalModel, Types::Volume) == 1);
    CHECK_FALSE(hasMessage(normal, "brute-force search found"));

    TreeModel bfModel;
    FfsParser bf(&bfModel);
    bf.setBruteForce(true);
    REQUIRE(bf.parse(image) == U_SUCCESS);
    CHECK(countItems(bfModel, Types::Volume) == 2);
    CHECK(countItems(bfModel, Types::File) == 2);
    CHECK(hasMessage(bf, "brute-force search found"));
    CHECK(ParserInvariants(&bfModel).verify(image).empty());

    // The volume found was parsed over once, in hundredths of the leaf's size, and no detector ran out
    CHECK(normal.getBruteForceWork().empty());
    const std::vector<std::pair<UString, UINT32>> work = bf.getBruteForceWork();
    REQUIRE(work.size() == 10);
    CHECK(str(work[0].first) == "volumes and stores");
    CHECK(work[0].second == 100 * inner.size() / (16 + inner.size()));
    for (size_t i = 0; i < work.size(); i++)
        CHECK(work[i].second < 6400);
}

TEST_CASE("The brute-force search looks inside an ACM, whose code can hold an image")
{
    const UINT32 moduleDwords = ACM_V3_HEADER_DWORDS + 0x1000;
    std::string acm = acmV3(moduleDwords, 4 * moduleDwords);
    const std::string inner = ffsVolume(std::vector<std::string>(
        1, ffsFile(0x22, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, std::string(64, 'x')))));
    acm.replace(0x800, inner.size(), inner);
    const UByteArray image = componentImage(acm);
    for (int bruteForce = 0; bruteForce < 2; bruteForce++) {
        CAPTURE(bruteForce);
        TreeModel model;
        FfsParser parser(&model);
        parser.setBruteForce(bruteForce != 0);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        REQUIRE(countItems(model, Types::IntelAcm) == 1);
        CHECK(countItems(model, Types::Volume) == 1 + bruteForce);
        CHECK((model.rowCount(firstItem(model, Types::IntelAcm)) > 0) == (bruteForce != 0));
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("A Boot Guard manifest stays with its file outside a volume, which the brute-force search finds")
{
    const std::string manifest = keyManifestV2();
    const std::string file = ffsFile(0x22, EFI_FV_FILETYPE_RAW, manifest);
    // The data of a padding file is a raw area. A file header with a wrong checksum before the manifest is data
    std::string broken = file;
    broken[0] = (char)(broken[0] ^ 1);
    for (int i = 0; i < 4; i++) {
        CAPTURE(i);
        const bool bruteForce = (i & 1) != 0, valid = i < 2;
        const std::string data = std::string(8, '\x3C') + (valid ? file : broken) + std::string(8, '\x3C');
        const UByteArray image =
            toBytes(topVolume(std::vector<std::string>(1, ffsFile(0xFF, EFI_FV_FILETYPE_PAD, data))));
        TreeModel normalModel, model;
        FfsParser normal(&normalModel), parser(&model);
        REQUIRE(normal.parse(image) == U_SUCCESS);
        parser.setBruteForce(bruteForce);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(countItems(model, Types::File) == countItems(normalModel, Types::File) + (valid && bruteForce));
        REQUIRE(countItems(model, Types::BootGuardManifest) == (!valid || bruteForce));
        if (valid && bruteForce) {
            const UModelIndex found = firstItem(model, Types::BootGuardManifest).parent();
            CHECK(model.type(found) == Types::File);
            CHECK(model.subtype(found) == EFI_FV_FILETYPE_RAW);
        }
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

// The brute-force search only adds items below leaves, so the items of the normal parse keep their rows
static bool sameFixedFlags(const TreeModel & normalModel, const UModelIndex & normalIndex,
                           const TreeModel & bfModel, const UModelIndex & bfIndex)
{
    if (normalIndex.isValid() && normalModel.fixed(normalIndex) != bfModel.fixed(bfIndex))
        return false;
    for (int i = 0; i < normalModel.rowCount(normalIndex); i++)
        if (!sameFixedFlags(normalModel, normalModel.index(i, 0, normalIndex), bfModel,
                            bfModel.index(i, 0, bfIndex)))
            return false;
    return true;
}

TEST_CASE("The brute-force search leaves the fixed flags of the normal items alone")
{
    // The padding before the find is fixed, which would fix the section and everything above it
    const std::string inner = ffsVolume(std::vector<std::string>(
        1, ffsFile(0x22, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, std::string(64, 'x')))));
    const UByteArray image = toBytes(ffsVolume(std::vector<std::string>(
        1, ffsFile(0x11, EFI_FV_FILETYPE_FREEFORM, ffsSection(0x30, std::string(16, 'j') + inner)))));

    TreeModel normalModel;
    FfsParser normal(&normalModel);
    REQUIRE(normal.parse(image) == U_SUCCESS);
    TreeModel bfModel;
    FfsParser bf(&bfModel);
    bf.setBruteForce(true);
    REQUIRE(bf.parse(image) == U_SUCCESS);
    REQUIRE(countItems(bfModel, Types::Volume) == 2);
    CHECK(sameFixedFlags(normalModel, UModelIndex(), bfModel, UModelIndex()));
}

TEST_CASE("The brute-force search skips a volume header whose checksum is wrong")
{
    // Drivers carry volume header templates they fill in at run time, with a checksum that doesn't match
    std::string inner = ffsVolume(std::vector<std::string>(
        1, ffsFile(0x22, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, std::string(64, 'x')))));
    inner[0x32] = (char)(inner[0x32] ^ 0x01);
    const UByteArray image = toBytes(ffsVolume(std::vector<std::string>(
        1, ffsFile(0x11, EFI_FV_FILETYPE_FREEFORM, ffsSection(0x30, std::string(16, 'j') + inner)))));

    TreeModel bfModel;
    FfsParser bf(&bfModel);
    bf.setBruteForce(true);
    REQUIRE(bf.parse(image) == U_SUCCESS);
    CHECK(countItems(bfModel, Types::Volume) == 1);
    // The file in the skipped volume is found on its own, as files outside volumes are
    CHECK(countItems(bfModel, Types::File) == 2);
}

struct ProgressCall {
    UINT8 phase;
    UINT64 done;
    UINT64 total;
};

struct ProgressLog {
    std::vector<ProgressCall> calls;
    bool stopInBruteForce;
};

static bool recordProgress(void* context, const UINT8 phase, const UINT64 done, const UINT64 total)
{
    ProgressLog* log = static_cast<ProgressLog*>(context);
    const ProgressCall call = { phase, done, total };
    log->calls.push_back(call);
    return !(log->stopInBruteForce && phase == FfsParser::ParsePhaseBruteForce);
}

static int countPhase(const ProgressLog & log, const UINT8 phase)
{
    int count = 0;
    for (size_t i = 0; i < log.calls.size(); i++)
        count += log.calls[i].phase == phase ? 1 : 0;
    return count;
}

TEST_CASE("Progress phases come in order and done never exceeds total")
{
    const std::string inner = ffsVolume(std::vector<std::string>(
        1, ffsFile(0x22, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, std::string(64, 'x')))));
    const UByteArray image = toBytes(ffsVolume(std::vector<std::string>(
        1, ffsFile(0x11, EFI_FV_FILETYPE_FREEFORM, ffsSection(0x30, std::string(16, 'j') + inner)))));

    TreeModel model;
    FfsParser parser(&model);
    parser.setBruteForce(true);
    ProgressLog log = { std::vector<ProgressCall>(), false };
    parser.setProgressCallback(recordProgress, &log);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    REQUIRE_FALSE(log.calls.empty());
    CHECK(log.calls.front().phase == FfsParser::ParsePhaseFirstPass);
    CHECK(log.calls.back().phase == FfsParser::ParsePhaseTreeCheck);
    CHECK(countPhase(log, FfsParser::ParsePhaseBruteForce) > 0);
    for (size_t i = 0; i < log.calls.size(); i++) {
        CHECK(log.calls[i].done <= log.calls[i].total);
        if (i > 0)
            CHECK(log.calls[i - 1].phase <= log.calls[i].phase);
    }
}

TEST_CASE("Stopping in the brute-force phase keeps a valid tree")
{
    const std::string inner = ffsVolume(std::vector<std::string>(
        1, ffsFile(0x22, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, std::string(64, 'x')))));
    const UByteArray image = toBytes(ffsVolume(std::vector<std::string>(
        1, ffsFile(0x11, EFI_FV_FILETYPE_FREEFORM, ffsSection(0x30, std::string(16, 'j') + inner)))));

    TreeModel model;
    FfsParser parser(&model);
    parser.setBruteForce(true);
    ProgressLog log = { std::vector<ProgressCall>(), true };
    parser.setProgressCallback(recordProgress, &log);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    // The search stops at its first report, and the tree check still runs
    CHECK(countPhase(log, FfsParser::ParsePhaseBruteForce) == 1);
    CHECK(countPhase(log, FfsParser::ParsePhaseTreeCheck) > 0);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("Stopping in the middle of a leaf keeps the finds before it and a valid tree")
{
    const std::string inner = ffsVolume(std::vector<std::string>(
        1, ffsFile(0x22, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, std::string(64, 'x')))));
    // A leaf reports progress every 10000h bytes searched, so the first report, which stops the search, comes
    // after the first volume and before the second, which a search that went on would find too
    const std::string data = std::string(16, 'j') + inner + std::string(0x10000, 'j') + inner;
    const UByteArray image = toBytes(
        ffsVolume(std::vector<std::string>(1, ffsFile(0x11, EFI_FV_FILETYPE_FREEFORM, ffsSection(0x30, data)))));

    TreeModel model;
    FfsParser parser(&model);
    parser.setBruteForce(true);
    ProgressLog log = { std::vector<ProgressCall>(), true };
    parser.setProgressCallback(recordProgress, &log);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(countItems(model, Types::Volume) == 2);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("A parse without a callback is the same as one with it")
{
    const std::string inner = ffsVolume(std::vector<std::string>(
        1, ffsFile(0x22, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, std::string(64, 'x')))));
    const UByteArray image = toBytes(ffsVolume(std::vector<std::string>(
        1, ffsFile(0x11, EFI_FV_FILETYPE_FREEFORM, ffsSection(0x30, std::string(16, 'j') + inner)))));

    TreeModel plainModel;
    FfsParser plain(&plainModel);
    plain.setBruteForce(true);
    REQUIRE(plain.parse(image) == U_SUCCESS);
    TreeModel reportedModel;
    FfsParser reported(&reportedModel);
    reported.setBruteForce(true);
    ProgressLog log = { std::vector<ProgressCall>(), false };
    reported.setProgressCallback(recordProgress, &log);
    REQUIRE(reported.parse(image) == U_SUCCESS);
    CHECK(countItems(plainModel, Types::Volume) == countItems(reportedModel, Types::Volume));
    CHECK(countItems(plainModel, Types::File) == countItems(reportedModel, Types::File));
}

TEST_CASE("The brute-force search lists each find once, and only the item a search found")
{
    const std::string inner = ffsVolume(std::vector<std::string>(
        1, ffsFile(0x22, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, std::string(64, 'x')))));
    const UByteArray image = toBytes(ffsVolume(std::vector<std::string>(
        1, ffsFile(0x11, EFI_FV_FILETYPE_FREEFORM, ffsSection(0x30, std::string(16, 'j') + inner)))));

    TreeModel normalModel;
    FfsParser normal(&normalModel);
    REQUIRE(normal.parse(image) == U_SUCCESS);
    CHECK(normal.getBruteForceFinds().empty());

    // The volume is listed, and the file in it is not, as it opens from the volume
    TreeModel bfModel;
    FfsParser bf(&bfModel);
    bf.setBruteForce(true);
    REQUIRE(bf.parse(image) == U_SUCCESS);
    const std::vector<UModelIndex> finds = bf.getBruteForceFinds();
    REQUIRE(finds.size() == 1);
    CHECK(bfModel.type(finds[0]) == Types::Volume);
}

static bool reportHas(const std::vector<UString> & report, const std::string & text)
{
    for (size_t i = 0; i < report.size(); i++)
        if (str(report[i]).find(text) != std::string::npos)
            return true;
    return false;
}

TEST_CASE("The report lists brute-force finds after the tree, with the item each was found in")
{
    const std::string inner = ffsVolume(std::vector<std::string>(
        1, ffsFile(0x22, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, std::string(64, 'x')))));
    const UByteArray image = toBytes(ffsVolume(std::vector<std::string>(
        1, ffsFile(0x11, EFI_FV_FILETYPE_FREEFORM, ffsSection(0x30, std::string(16, 'j') + inner)))));

    TreeModel model;
    FfsParser parser(&model);
    parser.setBruteForce(true);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    FfsReport report(&model);
    CHECK_FALSE(reportHas(report.generate(), "Items found by brute-force search"));
    const std::vector<UString> lines = report.generate(parser.getBruteForceFinds());
    CHECK(reportHas(lines, "Items found by brute-force search"));
    // The found volume sits in the unknown section of the outer file
    const std::vector<UModelIndex> finds = parser.getBruteForceFinds();
    REQUIRE(finds.size() == 1);
    CHECK(reportHas(lines, " | found in " + str(model.name(finds[0].parent()))));
}

// A brute-force search on an unknown section that holds two files after three bytes, the second one at the given
// offset past the end of the first
static void bruteForceTwoFiles(const size_t gap, FfsParser & parser, UByteArray & image)
{
    const std::string first =
        ffsFile(0x22, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, std::string(36, 'x')));
    const std::string second =
        ffsFile(0x33, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, std::string(36, 'y')));
    const std::string body = std::string(3, 'j') + first + std::string(gap, 'k') + second + std::string(5, 'z');
    image = toBytes(
        ffsVolume(std::vector<std::string>(1, ffsFile(0x11, EFI_FV_FILETYPE_FREEFORM, ffsSection(0x30, body)))));
    parser.setBruteForce(true);
    REQUIRE(parser.parse(image) == U_SUCCESS);
}

TEST_CASE("The brute-force search counts the steps between files from the first file of a run")
{
    // The first file is 40h bytes long, at an offset that is not a multiple of 4. The next one right after it is
    // on its run's 8-byte step, and the one a byte further is only on a step counted from the start of the data
    for (size_t gap = 0; gap < 2; gap++) {
        TreeModel model;
        FfsParser parser(&model);
        UByteArray image;
        bruteForceTwoFiles(gap, parser, image);
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK(countItems(model, Types::File) == 3);
        CHECK(parser.getBruteForceFinds().size() == 2);
    }
}

TEST_CASE("A region no parser is made for is searched for volumes like other raw data")
{
    const UINT8 types[] = { Subtypes::EcRegion, Subtypes::Reserved2Region };
    for (size_t i = 0; i < sizeof(types) / sizeof(types[0]); i++) {
        CAPTURE(i);
        std::vector<std::vector<UINT16>> regions;
        regions.push_back(region(types[i], 1, 2));
        regions.push_back(region(Subtypes::BiosRegion, 3, 3));
        const std::string volume = ffsVolume(std::vector<std::string>(), 0x1000);
        const UByteArray image = toBytes(
            intelDescriptor(regions) + std::string(0x800, '\x5A') + volume + std::string(0x800, '\xFF') + volume);
        TreeModel model;
        FfsParser parser(&model);
        (void)parser.parse(image);
        REQUIRE(countItems(model, Types::Volume) == 2);
        const UModelIndex found = firstItem(model, Types::Volume);
        CHECK(model.subtype(found.parent()) == types[i]);
        CHECK(model.offset(found) == 0x800);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("Data outside of every region of an Intel image is searched for volumes like other raw data")
{
    // Block 2 is in no region, and so are the two blocks behind the BIOS region in block 3
    std::vector<std::vector<UINT16>> regions;
    regions.push_back(region(Subtypes::EcRegion, 1, 1));
    regions.push_back(region(Subtypes::BiosRegion, 3, 3));
    const std::string volume = ffsVolume(std::vector<std::string>(), 0x800);
    const std::string junk(0x800, '\x5A');
    const UByteArray image = toBytes(intelDescriptor(regions)
                                     + std::string(0x1000, '\x5A')
                                     + junk
                                     + volume
                                     + ffsVolume(std::vector<std::string>(), 0x1000)
                                     + volume
                                     + junk
                                     + std::string(0x1000, '\x5A'));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex root = model.index(0, 0);
    REQUIRE(model.subtype(root) == Subtypes::IntelImage);
    REQUIRE(countItems(model, Types::Volume) == 3);
    std::vector<UINT32> bases;
    for (int i = 0; i < model.rowCount(root); i++)
        if (model.type(model.index(i, 0, root)) == Types::Volume)
            bases.push_back(model.base(model.index(i, 0, root)));
    REQUIRE(bases.size() == 2);
    CHECK(bases[0] == 0x2800);
    CHECK(bases[1] == 0x4000);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

// The PKCS#1 v1.5 signature with SHA-256 of the signed part of hpControllerFirmware, made with the published
// 2048-bit test key of manifestKeyModulus and the exponent 65537. Big-endian
static const char* hpControllerSignature =
    "295C601A4F0F3259EB9618B69C74CF7B93F516CFE5E06D80D16EBFF4CEF4D65AE37A1D4882CACC6DA80BF28A8A469B6D"
    "56CE515F6603606640691D21740E67E759FD5BCF2964DCBB85EB29D28F7906FDC495ED4D6821D050165BBA9F3DBCB348"
    "946E9000E612B3AB62704DF1DA6089A9AA9EBA99036EA4F8964AFB3D9B0CEDA4015164E8724738026F414436B82E8396"
    "ED15DBCE31D1F8CEE279866ECFF5F17C20B17F25DF75E9AF09C12F7454FE83B08F8A824AE27BD16545AD2D0E009C8D6C"
    "46983CF7A9BCFA6773783DCF5CC66C873B878D2AD5BC8D66CD44F7D4CBF40D160C45B5CF0211497BE04D4AB51C87233D"
    "836F39542B7F8AD7218437346BDB52A1";

// HP controller firmware of the first layout: an RSA-2048 key, the key's signature, the signature of all from the
// load table on, then the table, 100h bytes of code, a block of 1Ch bytes and 20h bytes of data
static std::string hpControllerFirmware()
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

// Parts that HP controller firmware loads later, with the given tags. Each has 10h bytes and one more per part
// before it, as the parts follow each other without alignment
static std::string hpControllerParts(const std::vector<UINT32> & tags)
{
    std::string parts(8, '\0');
    put(parts, 0, 0x4C4F4144, 4);
    put(parts, 4, tags.size(), 4);
    for (size_t i = 0; i < tags.size(); i++) {
        std::string header(12, '\0');
        put(header, 0, tags[i], 4);
        put(header, 4, parts.size() + 12, 4);
        put(header, 8, 0x10 + i, 4);
        parts += header + std::string(0x10 + i, '\x77');
    }
    return parts;
}

// HP controller firmware of the newest layout, with a 3072-bit key and no right signature: a loader, the signed
// block it loads, and the parts behind that block
static std::string hpControllerFirmwareWithLoader(const std::string & parts)
{
    std::string loader(0x40 + 0x200, '\x3C');
    loader.replace(0, 0x40, std::string(0x40, '\0'));
    put(loader, 0, 0x16788761, 4);
    put(loader, 4, 0x0000CCCC, 4);
    put(loader, 0x10, 0x100D2000, 4);
    put(loader, 0x14, 0x100D2010, 4);
    put(loader, 0x18, 0x200, 4);
    const std::string names = std::string("HP EpSC 24 ROM v11.02") + '\0' + "HP EpSC 24 L1 FW v14.00.00.00" + '\0';
    loader.replace(0x80, names.size(), names);
    std::string block(0x2C60, '\0');
    put(block, 0, 0x16788761, 4);
    put(block, 4, 0xFFFFFF01, 4);
    block.replace(0xC, 0x180, std::string(0x180, '\xC3'));
    put(block, 0x2C20, 0x00090826, 4);
    put(block, 0x2C24, 0x10080000, 4);
    put(block, 0x2C28, 0x10080010, 4);
    put(block, 0x2C2C, 0x300, 4);
    put(block, 0x2C34, 0x40, 4);
    if (!parts.empty()) {
        put(block, 0x2C54, block.size() + 0x340, 4);
        put(block, 0x2C58, parts.size(), 4);
    }
    return loader + block + std::string(0x340, '\x5A') + parts;
}

TEST_CASE("HP controller firmware in non-UEFI data is an item, and its signature is checked")
{
    for (int i = 0; i < 2; i++) {
        CAPTURE(i);
        const bool changed = i != 0;
        std::string firmware = hpControllerFirmware();
        if (changed)
            firmware[0x340] = '\x3D';
        const std::string area = std::string(0x100, '\x11') + firmware + std::string(0x200, '\xFF');
        const UByteArray image = toBytes(area + ffsVolume(std::vector<std::string>(), 0x1000));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        REQUIRE(countItems(model, Types::ControllerFirmware) == 1);
        const UModelIndex item = firstItem(model, Types::ControllerFirmware);
        CHECK(model.subtype(item) == Subtypes::UnknownControllerFirmware);
        CHECK(model.name(item) == UString("HP controller firmware"));
        CHECK(model.base(item) == 0x100);
        CHECK(model.headerSize(item) == 0x330);
        CHECK(model.bodySize(item) == 0x13C);
        const std::string info = str(model.info(item));
        CHECK(info.find("Type: 01F14444h\nVersion: 00041329h\nLoad address: 10040000h\nEntry point: 10040010h\n"
                        "Code size: 100h (256)\n")
              != std::string::npos);
        CHECK(model.text(item).isEmpty());
        const std::string check = std::string("Signature: ") + (changed ? "invalid" : "valid");
        CHECK(info.find(check) != std::string::npos);
        const std::string security = str(parser.getSecurityInfo());
        CHECK(security.find("HP controller firmware found at base 100h\n") != std::string::npos);
        CHECK(security.find("RSA public key:\n6BFF67032A6B05BC") != std::string::npos);
        CHECK(security.find(check) != std::string::npos);
        CHECK(hasMessage(parser, "HP controller firmware signature is invalid") == changed);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("The texts in HP controller firmware tell its kind, chip, version and compile date")
{
    const std::string date = std::string("Jul 14 2026") + '\0' + "\nCompile Date:%s";
    const struct {
        std::string code;
        UINT32 version;
        UINT8 subtype;
        const char* text;
        const char* info;
    } cases[] = {
        { "SIO FW version: %X.%X.%X", 0x00090826, Subtypes::SuperIoControllerFirmware, "9.8.26",
          "Kind: Super I/O\nVersion: 9.8.26 (00090826h)\nLoad address" },
        { "ThreadX version\nFW version: NPCD324H", 0x00142700, Subtypes::SuperIoControllerFirmware,
          "14.27.0, NPCD324H",
          "Kind: Super I/O\nChip: Nuvoton NPCD324H\nVersion: 14.27.0 (00142700h)\nOperating system: ThreadX\n" },
        { "EC Battery **** NPCX4MNX RESET ****" + date, 0x00161D00, Subtypes::EmbeddedControllerFirmware,
          "16.1D.00, NPCX4MNX",
          "Kind: Embedded controller\nChip: Nuvoton NPCX4MNX\nVersion: 16.1D.00 (00161D00h)\n"
          "Compile date: Jul 14 2026\n" },
        // The controller's code can hold the firmware of other chips, and the date of a library isn't its own
        { "EC Battery FW version: LPC55S16 Jul 14 2026" + std::string(1, '\0') + "fblib Compile Date:%s", 0,
          Subtypes::EmbeddedControllerFirmware, "",
          "Kind: Embedded controller\nVersion: 00000000h\nLoad address" },
        { "devices/LPC55S16/drivers", 0, Subtypes::UnknownControllerFirmware, "LPC55S16",
          "Chip: NXP LPC55S16\nVersion: 00000000h\nLoad address" },
        { "Jul 14 2O26" + std::string(1, '\0') + "\nCompile Date:%s", 0, Subtypes::UnknownControllerFirmware, "",
          "Type: 01F14444h\nVersion: 00000000h\n" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string firmware = hpControllerFirmware();
        put(firmware, 0x308, cases[i].version, 4);
        firmware.replace(0x340, cases[i].code.size(), cases[i].code);
        const UByteArray image = toBytes(ffsVolume(std::vector<std::string>(), 0x1000) + firmware);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex item = firstItem(model, Types::ControllerFirmware);
        REQUIRE(item.isValid());
        CHECK(model.subtype(item) == cases[i].subtype);
        CHECK(str(model.text(item)) == cases[i].text);
        CHECK(str(model.info(item)).find(cases[i].info) != std::string::npos);
    }
}

TEST_CASE("The loader and the parts of HP controller firmware are items next to it")
{
    std::vector<UINT32> tags;
    tags.push_back(0x44494354); // "DICT"
    tags.push_back(0xD4445054); // "TDPT" with its flag
    for (int i = 0; i < 2; i++) {
        CAPTURE(i);
        const bool withParts = i == 0;
        const UByteArray image =
            toBytes(hpControllerFirmwareWithLoader(withParts ? hpControllerParts(tags) : std::string())
                    + std::string(0x40, '\xFF')
                    + ffsVolume(std::vector<std::string>(), 0x1000));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        REQUIRE(countItems(model, Types::ControllerFirmware) == (withParts ? 5 : 2));
        const UModelIndex loader = firstItem(model, Types::ControllerFirmware);
        CHECK(model.subtype(loader) == Subtypes::ControllerFirmwareLoader);
        CHECK(model.headerSize(loader) == 0x40);
        CHECK(model.bodySize(loader) == 0x200);
        CHECK(model.text(loader) == UString("HP EpSC 24 L1 FW v14.00.00.00"));
        CHECK(str(model.info(loader))
                  .find("Type: 0000CCCCh\nVersion: HP EpSC 24 L1 FW v14.00.00.00\nLoad address: 100D2000h\n"
                        "Entry point: 100D2010h\n")
              != std::string::npos);
        const UModelIndex block = model.index(1, 0, loader.parent());
        CHECK(model.subtype(block) == Subtypes::UnknownControllerFirmware);
        CHECK(model.headerSize(block) == 0x2C60);
        CHECK(model.bodySize(block) == 0x340);
        const std::string security = str(parser.getSecurityInfo());
        CHECK(security.find("HSS public key 4:\n") != std::string::npos);
        CHECK(security.find("HSS signatures: not verified, HSS isn't supported\n") != std::string::npos);
        if (withParts) {
            const UModelIndex parts = model.index(2, 0, loader.parent());
            CHECK(model.subtype(parts) == Subtypes::ControllerFirmwareParts);
            CHECK(str(model.info(parts)).find("Number of parts: 2") != std::string::npos);
            REQUIRE(model.rowCount(parts) == 2);
            CHECK(model.subtype(model.index(0, 0, parts)) == Subtypes::ControllerFirmwarePart);
            CHECK(model.name(model.index(0, 0, parts)) == UString("DICT"));
            CHECK(model.name(model.index(1, 0, parts)) == UString("TDPT"));
            CHECK(model.bodySize(model.index(1, 0, parts)) == 0x11);
        }
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("The parts inside the code area of HP controller firmware split it")
{
    const std::string parts = hpControllerParts(std::vector<UINT32>(2, 0x5247424B)); // "RGBK"
    std::string firmware = hpControllerFirmware();
    firmware.replace(0x330, 0x40, std::string(0x40, '\xFF'));
    firmware.replace(0x330 + 0x40, parts.size(), parts);
    const size_t behind = 0x13C - 0x40 - parts.size();
    firmware.replace(0x330 + 0x40 + parts.size(), behind, std::string(behind, '\xFF'));
    const UByteArray image = toBytes(ffsVolume(std::vector<std::string>(), 0x1000) + firmware);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex block = firstItem(model, Types::ControllerFirmware);
    REQUIRE(block.isValid());
    CHECK(model.subtype(block) == Subtypes::ControllerFirmwareParts);
    REQUIRE(model.rowCount(block) == 3);
    CHECK(model.text(block).isEmpty());
    CHECK(str(model.info(block)).find("Type: 01F14444h\nKind: Parts only\nVersion: ") != std::string::npos);
    CHECK(model.type(model.index(0, 0, block)) == Types::Padding);
    CHECK(model.subtype(model.index(0, 0, block)) == Subtypes::OnePadding);
    CHECK(model.bodySize(model.index(0, 0, block)) == 0x40);
    const UModelIndex list = model.index(1, 0, block);
    CHECK(model.subtype(list) == Subtypes::ControllerFirmwareParts);
    CHECK(model.offset(list) == 0x330 + 0x40);
    REQUIRE(model.rowCount(list) == 2);
    CHECK(model.name(model.index(0, 0, list)) == UString("RGBK"));
    CHECK(model.subtype(model.index(2, 0, block)) == Subtypes::OnePadding);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("The parts of HP controller firmware are found without the firmware, and only when all of them fit")
{
    const std::vector<UINT32> tags(2, 0xC9464353);
    std::string cases[5];
    for (int i = 0; i < 5; i++)
        cases[i] = hpControllerParts(tags);
    put(cases[1], 4, 3, 4);           // More parts than there are
    put(cases[2], 8, 0x00464353, 4);  // A tag that isn't text
    put(cases[3], 12, 0x15, 4);       // Data that doesn't follow its header
    put(cases[4], 16, 0xFFFFFFF0, 4); // A part larger than the data
    for (int i = 0; i < 5; i++) {
        CAPTURE(i);
        const UByteArray image = toBytes(ffsVolume(std::vector<std::string>(), 0x1000) + cases[i]);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(countItems(model, Types::ControllerFirmware) == (i == 0 ? 3 : 0));
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

// The PKCS#1 v1.5 signature with SHA-256 of the payload of smscControllerFirmware, made with the published test
// key of manifestKeyModulus. Big-endian
static const char smscControllerSignature[] =
    "063BADCDDC157EEE47146AF04B624BA0C6FC802B36E9E0E204ECA055E0B154A506F7DAD61FC5AEA03FFBFF1D573269DD"
    "8AD5704618BFA4145F1963E5BD298CC76883542A8BA18F252FCA3B14EF7632D619589877B40798AB3583D54EF06D5F01"
    "8D2F2188DE08EB4081A7FBFB2A2D8F20A856A7E0E54AF0E9F8208D92ABE4768F327E7F1C9540265DBADBBEC26649504D"
    "BE45109B973AFC3EA8180E047C6CF4E8D1F95AFC1F75BD128D7D99C9499D637269AC2E2321A3CEDBA1C96DBBBA242E8A"
    "D710DE50AD0FFD49DDDE91908602056638886A867A7343D8E89A446A8AC6937DEDFC9D684F1A22C7CC0CFB032E89803C"
    "A24196245998D2C67CD8A3A8A59884CF";

// SMSC controller firmware: a header with an RSA-2048 key and a signature of its own, 80h bytes of payload and the
// payload's signature. The key and the signatures are little-endian
static std::string smscControllerFirmware()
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

TEST_CASE("SMSC controller firmware is an item, and the signature of its payload is checked")
{
    for (int i = 0; i < 2; i++) {
        CAPTURE(i);
        const bool changed = i != 0;
        std::string firmware = smscControllerFirmware();
        if (changed)
            firmware[0x250] = '\x3D';
        const std::string area = std::string(0x100, '\x11') + firmware + std::string(0x200, '\xFF');
        const UByteArray image = toBytes(area + ffsVolume(std::vector<std::string>(), 0x1000));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        REQUIRE(countItems(model, Types::ControllerFirmware) == 1);
        const UModelIndex item = firstItem(model, Types::ControllerFirmware);
        CHECK(model.subtype(item) == Subtypes::EmbeddedControllerFirmware);
        CHECK(model.name(item) == UString("SMSC controller firmware"));
        CHECK(model.base(item) == 0x100);
        CHECK(model.headerSize(item) == 0x240);
        CHECK(model.bodySize(item) == 0x80);
        CHECK(model.tailSize(item) == 0x100);
        CHECK(model.text(item).isEmpty());
        const std::string check = std::string("Signature: ") + (changed ? "invalid" : "valid");
        CHECK(str(model.info(item))
                  .find("Header version: 0\nFlags: 020300h\nLoad address: 00100000h\n"
                        "Entry point: 00100164h\nCode size: 80h (128)\n"
                        + check)
              != std::string::npos);
        const std::string security = str(parser.getSecurityInfo());
        CHECK(security.find("SMSC controller firmware found at base 100h\n") != std::string::npos);
        CHECK(security.find("RSA public key:\n6BFF67032A6B05BC") != std::string::npos);
        CHECK(security.find(check) != std::string::npos);
        CHECK(hasMessage(parser, "SMSC controller firmware signature is invalid") == changed);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("The texts in SMSC controller firmware tell its kind, chip and compile date")
{
    std::string firmware = smscControllerFirmware();
    const std::string code =
        std::string("**EC ") + '\0' + "Jul 14 2026" + '\0' + "\nCompile Date:%s" + '\0' + "MEC1322";
    firmware.replace(0x250, code.size(), code);
    const UByteArray image = toBytes(ffsVolume(std::vector<std::string>(), 0x1000) + firmware);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex item = firstItem(model, Types::ControllerFirmware);
    REQUIRE(item.isValid());
    CHECK(model.subtype(item) == Subtypes::EmbeddedControllerFirmware);
    CHECK(model.text(item) == UString("MEC1322"));
    CHECK(str(model.info(item))
              .find("Flags: 020300h\nKind: Embedded controller\n"
                    "Chip: Microchip MEC1322\nCompile date: Jul 14 2026\nLoad address")
          != std::string::npos);
}

TEST_CASE("The start of SMSC controller firmware stays padding when the rest doesn't fit")
{
    // Another payload offset, another exponent, no payload, and a payload that leaves no room for its signature
    const struct {
        size_t offset;
        UINT64 value;
        size_t width;
    } changes[] = { { 0x14, 0x40, 4 }, { 0x20, 3, 4 }, { 0x10, 0, 2 }, { 0x10, 3, 2 }, { 0x4, 1, 1 } };
    for (size_t i = 0; i < sizeof(changes) / sizeof(changes[0]); i++) {
        CAPTURE(i);
        std::string firmware = smscControllerFirmware();
        put(firmware, changes[i].offset, changes[i].value, changes[i].width);
        const UByteArray image = toBytes(ffsVolume(std::vector<std::string>(), 0x1000) + firmware);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(countItems(model, Types::ControllerFirmware) == 0);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

// The signatures of HP's signed range tables in the images below, made with the published test key of
// manifestKeyModulus. Big-endian
static const char hpRangesV2Signature1[] =
    "A19DE54179CFE398842F947812C61AB9834576E5CF15F1D984DACF465ED54D3A40B298337AFC99087D75D75C2E40AD55"
    "110CBB05A3F6577AD43D8D6AC50274CC9DE0AE0A69795B6B04B3906B3D60599A061A3BC4E962CF700F05AC6D54F10D9B"
    "5D20D4A8F671B86E65A7C13DF5888C39805A984FBDA11E19A19717787A545376354BBFD9A7C810A7F9D8D9B4E73678E8"
    "AEAF2E7117CB472F2782122C3FC42EF6458D9C35E4FCAA76BC9DF3F9A865EA07548176708F234999DC434A48F316ECA5"
    "B88D89D987B899FD9DC5F2A37EF95CFCB92924F4A8793C2F2A5DCE0EE7974D57DE030D195A91DC69DAEF9654CD805D92"
    "811BF7AC26C2005A43399DE3E271287B";
static const char hpRangesV2Signature2[] =
    "A020E2AD8B2DF0A22AAD5D98D76610106295248CF512EC44A6FFB9D273AE4A238AAFA183E4F5F0A87407934745AC43C9"
    "D31E1679AA4900B38ECDFC4E988897FC48EADD20638E31C5FCDA6087E44532A86F0F6314B61456F861C7C961CD5F9847"
    "7D10DE11DACDA8D39683B4688313CDDB5884E47F43C2879B12FD702CE983AB583775FBD884A05890BF458CA19F3145F6"
    "6EB3842A56A12E7C3B7EE52EC3B8054B4E926DFD39DF4D2798B4B14B1B888A3A636CBB48FCD16459DB2C739FA07D0B04"
    "9B22417225DC713E1FA1700A7F31A7E5295F8321EE118348D77F680DB2E222F95DB2336AF5C231A6271CEABF3C845F70"
    "41967D52BE6A8EBED9AF9D484B418B65";
static const char hpRangesV2TableSignature[] =
    "A02AEF9E5313BF07280B01F7CA75C769CE68617B577587FB265021FC18A234CF6939D4BC138D1C35BFEBEE901700BC17"
    "A59394D52B63D612FAD2E6FE2A5C1FDC443A5731673B8CA426D8042E65FC9A4DC107885567B9A255F3BA665429FA032B"
    "AEB2E5CC4CE3BC708BA7B63A8CABB5AEF2C434D334146DEC6204D3CDC5F0B6C8C1B37F8556D71D23C38432539FB8519E"
    "BB0D87096785EFCF7EA29D87B3E480CA3FF267DCC25715D34D6BBF115166A7A4F3A320BE73316B4BC2E0D3920FF35EE1"
    "548CBFD448FAAB2152D7438321250FB927D65AB6558A72EF8ED0A4E1DE1C577FC63FC6A70B37CEE9009BF9C28E03693E"
    "9DC3DC0D98FEEC5456984D9E7D6A76E2";
static const char hpRangesV2HeaderSignature[] =
    "74DF2EC81F655CC9E84F67DBA8F8D3C363B3C85AD37BF816447D409D2B265B91AD7AA8E4A4B05CC40F96A56D79FBB023"
    "9F51D85157E2D3D0B895AF00B02F1C1828C6DAD7E122B884A9085533842BD8AA7A5252A223FD337680FD1889077EA206"
    "7AA8B486293571AE4CDA22C41371D244806CA787E3DA268729A93CF8E1B03680E499805ACD057C215EEDAD0B3268F5A5"
    "EADDB1388FBED4AFE5951FB1647B166226AFDEE457F97B7209824AF92EC4F0D8B3EB3EFE47176D3099366CD36C2843B6"
    "414311DB8D4F0BDBBDA82527493713B0DFC5FF94CD70FF2404421FA3D7AC8C19E7C4683A6D3DB4CA3D9889B5DF635125"
    "5B7DE0EFB254AE9CC28068ACBE5C4043";
static const char hpRangesV1Signature1[] =
    "8FAF84CA6B72FF3BEB3C275597C8B324D51D8E8440A1B448D39A52F55D9120ADA924D702A7D652A798C9CCBE1759E815"
    "EA917596B48BAB96104B08B606BC5283F6289236962D7FEFC0E2A0F5DCBE8CCC7D5CF6547DA2D9B7B35BF16997A76463"
    "5D2216DEE1B4BD807BF1FA348234506207F1AD0E6944CDF3D810AAF0CCFDE2A187DFD816B8D7E0719541ACF5612372C3"
    "97E1A18D12BE64EE30384B3F1AD55641AA39CEE3776D73BF95E74532F1ABA9E4DAF8DFBE148DB0E90B8855BEEA0ADE3B"
    "5A2336DB1DC06D9D9975A5094E80E615D3E2CA4F9F62ED2F639EA6BDF34EA1CA10162EFE09BFD48D1E15B7AFE28D0750"
    "7FB2E3457C2E58C8A57D206D74532D2E";
static const char hpRangesV1Signature2[] =
    "21D8398A4C6E94A51A4D7F38DD59BF43B408F9E3609EB68FA343E4684702EF22427E06D5DDC95BD7810CC51FC476A42D"
    "0AC977B2324F1EC9CA4237E21AB4F9E2E8B89C542AA960FBD38277A6624BD92FE9D9E59E778570FF04D832DDD64CC9B7"
    "47E262D62A73DBA481E93A3A2AB496675109E7A4AB4431A8E29CF5A5C458059E9CA9FFB82E7FAA111EC09C9B42825FE4"
    "2EC19E2C17A1E514DF170FD2C3A67676FA7113540000DA4F01C32FEDE8CD4F838C8EC8D7E5C2973507565DF6F922A866"
    "CC94FE504BDEAE294992632BF7D5EFF2220C3A19F501745F47A31DE047447258CF40B99E4FFFF79991AE4A877EC2E2B9"
    "44E396B69BC63AE40F6BE3EA294D2308";
static const char hpRangesV1TableSignature[] =
    "96B73AAC6B0CB3EE7A9083FBB5011B42EC21A6A8970D529F1FFA54E943A8631F39DB3745D0E9A2102BF3C51A109330B9"
    "C9905A246A55F9F6FBE8EF45FB0BB034B7B52DA33A33ED89093E6EA21957B3CBF5D8677C4B712C85C1D4182886D20DA3"
    "07CBA8931FFF28E449825693C04271E58B0AE90AD3C2A8C6D28DB93AF234A9C788298944E43934C85CDA9BC29EFA4D00"
    "7C17CBEAC54BC0FEB3531498A3A5BC24E5B459409827BC4A807C080ED7AF9D322910CFB63FB1FA608EEBBA23D604AF5F"
    "A9EBAC74C6FAC181DCEF6A3527BA3A0CE96226E2E1B9AF3BD4208CB52239D212FB694F8DAE41F78F8166BFEFCDBE41BC"
    "0FBF139CBF0A8DD02A5FB35D1B20B86F";
static const char hpRangesV1HeaderSignature[] =
    "B8BC8AB0C7752A1E32CA0B5707099A2C702E9756AFC1E0DFF5E4A4C15470EE8B926A06E3A0459B8238E4A6E723B7D5DE"
    "D8C047739CC0716C02FE513D80FCD0D0072FF42F152226DA21807043DA631FA8335A974BBAA4108948BD3E0739C36794"
    "1A708405DFEDD8511F3C1AC9E85A6FADD4860BF9923A6728C42E888CA8D8A68931718BB9F3A2CCD9CC86A48D1BE59CF2"
    "53E8FD753892DCA3D82746202EB32A7639B975DB936D32811C2AAD000A2BA54AD4DACE9F0FEC1D2AED32685EC80A62F1"
    "0D811C6FA470CBE665A0B66C1783E1E0BF7EBD3334EBD57EE95D0513DE3ADBF83A376787005F4EB3EE052AD9F4392C9F"
    "F45C38D0A522B62938DDC19E3EEF79D2";
static const char hpRangesSplitSignature1[] =
    "17EBEBF0D7015C7F9FB1BF79C82A7523730F339719C628A54F3D8ED806B4501C6105D88361D0AA2002E50FC32988C748"
    "678BC6460E737332A84E4DD76BDEB5443F4AE8F8EE9665B52CD304C92B7E83551CCABA92EE31A32E8ACDAE70DBA05C97"
    "795B1C83263F5B2CECF9DABC6DE0F471CF8D34D21D21615D9EA977B2EF1EB36D51AF8FB42595CDAB350EBA12D75E4A36"
    "BBF87153EC155E4CD58A210C1CB16504160F5442EA928DE0EDA1BC15EEF7939BE374F2500CD728CA956057BEA13614B6"
    "CC6559CE433CD5858A24DFF9D326FDCFBE8ECEE78E0D97A79471D78164949E2D0135D716C1EC068E90C2FAA906479972"
    "E32D00383AD4C8AEA543EC24920B4EFF";
static const char hpRangesSplitTableSignature[] =
    "9F7A712A966324654F2F92C6C54DE86F105E56719B4F41D00B855509540C7F88995823D2FAC973154787743BC47BB265"
    "1939F5686B129C2C1961E588F0540C6D6329BA67F28677A521D424F3EADEFA6A26376F6D07377DB530DD2B106BC95409"
    "29A449BFFD1C101795C26F71FEB8B648055F67A0CC2D426E48346315414DBEDF70D9EE2A87C0C68611821047D961F408"
    "E284D3DC32DC4650C53387DE872B485C05AE4A779A113D0A19711F06415D2BB539A141D9A6947FCA56B7875723AABD88"
    "1B36651AE9F653B81474D0A8F1EAC9CA065ED88D4C817607A54D63D1A8AF0D5123A3BB26D13E7BFA5092EAA69FBD1F40"
    "EF489B97788E39FEF34897371FFDDF29";
static const char hpRangesSplitHeaderSignature[] =
    "2ACD506A626CAC9C4471F62A6423BB2BBBB142D103EC720A9CF0D35C4DDD3B100963AC349D6A0E53228E0CD9C237DA00"
    "23938197344152B422D58E44383276363D22B5399657E5BBECD833F780C63CB34416BE2BA40B6DB2C6680F8C01C7338A"
    "F8D866C05D559D6EED685348C98B0D812D27E3564E739FB184AE0F41122842A2F81BCFF807B9BFE5A72910DF193392CF"
    "2B42D4106EAE98D98072F50C80EBD75033AFD843CDF4906EB1E6A5F9BC4D25334AB56B781FE95B6CE869A9DD6CDA29A1"
    "3098EB010BF22964AE653541F4D8B46CF6E59D4950EB80FB448305B9627E3B410E4116B10C63E3BD9B0A39A6F46D3638"
    "26963E9EC32C077EA7A7A3D7AA909568";

#define HP_TEST_ADDRESS(Offset) (0xFFFF0000UL + (Offset))

// HP's signed range table of version 1 or 2 with four ranges, the signatures of one or two of them, and a header
// with a name, a date, a version and more ranges, given by their offsets from the header's own size field
static std::string hpRangeTable(const UINT32 version, const std::vector<std::pair<UINT32, UINT32>> & ranges,
                                const std::vector<std::pair<UINT32, std::pair<UINT32, UINT32>>> & named,
                                const std::vector<const char*> & signatures)
{
    std::string table(0x678, '\xFF');
    table.replace(0, 0x10, std::string(0x10, '\0'));
    put(table, 0x4, version, 4);
    put(table, 0xC, 0x100, 4);
    for (size_t i = 0; i < ranges.size(); i++) {
        put(table, 0x10 + i * 8, ranges[i].second != 0 ? HP_TEST_ADDRESS(ranges[i].first) : 0xFFFFFFFF, 4);
        put(table, 0x14 + i * 8, ranges[i].second, 4);
    }
    const UINT32 header = 0x230;
    table.replace(header, 0x148, std::string(0x148, '\0'));
    put(table, header, 0x140, 4);
    put(table, header + 4, 0x234, 4);
    put(table, header + 8, version, 4);
    table.replace(header + 0x10, 3, "S95");
    put(table, header + 0x20, 2026, 4);
    put(table, header + 0x24, 10, 2);
    put(table, header + 0x26, 12, 2);
    put(table, header + 0x28, 25, 2);
    put(table, header + 0x2E, 1, 2);
    for (size_t i = 0; i < named.size(); i++) {
        put(table, header + named[i].first, HP_TEST_ADDRESS(named[i].second.first), 4);
        put(table, header + named[i].first + 4, named[i].second.second, 4);
    }
    // The signatures of the two ranges, then those of the table and the header
    const UINT32 places[] = { 0x30, 0x130, 0x378, 0x478 };
    for (size_t i = 0; i < signatures.size(); i++) {
        if (signatures[i] == NULL)
            continue;
        const std::string signature = bytesOfHex(signatures[i]);
        table.replace(places[i], signature.size(), std::string(signature.rbegin(), signature.rend()));
    }
    return table;
}

// A 64 KB flash image without a volume top file: the second range, controller firmware with the key, the table,
// and the first range 1000h behind the table, followed by what the table names. A table with two signatures comes
// with a twin, which would stand 1000h in front of the second range
static std::string hpRangeImage(const std::string & firmware, const std::string & table, const bool twin = true)
{
    std::string image(0x10000, '\xFF');
    image.replace(0, 0x1000, std::string(0x1000, '\x66'));
    image.replace(0x1000, firmware.size(), firmware);
    image.replace(0x2000, table.size(), table);
    image.replace(0x3000, 0x1000, std::string(0x1000, '\x11'));
    image.replace(0x4000, 0x800, std::string(0x800, '\x22'));
    image.replace(0x4800, 0x100, std::string(0x100, '\x33'));
    image.replace(0x4900, 0x100, std::string(0x100, '\x44'));
    image.replace(0x4A00, 0x100, std::string(0x100, '\x55'));
    image.replace(0x5000, 0x1000, ffsVolume(std::vector<std::string>(), 0x1000));
    if (twin)
        image.replace(0x6000, table.size(), table);
    return image;
}

static std::string hpRangeTableV2()
{
    return hpRangeTable(
        2, { { 0x3000, 0x800 }, { 0, 0x800 }, { 0x3000, 0x1000 }, { 0, 0x1000 } },
        { { 0x49, { 0x4000, 0x800 } },
          { 0x11E, { 0x4800, 0x100 } },
          { 0x126, { 0x4900, 0x100 } },
          { 0x12E, { 0x4A00, 0x100 } } },
        { hpRangesV2Signature1, hpRangesV2Signature2, hpRangesV2TableSignature, hpRangesV2HeaderSignature });
}

// The ranges of the table above, which are items in it. The last two are those of its signatures, whose checks
// are in their info
static void checkHpRangeItems(const TreeModel & model, const UModelIndex & table, const std::string & firstCheck,
                              const std::string & secondCheck)
{
    const struct {
        const char* name;
        const char* info;
        std::string check;
    } ranges[] = {
        { "Flash range", "Range address: FFFF3000h\nRange size: 800h (2048)", "" },
        { "Flash range", "Range address: FFFF0000h\nRange size: 800h (2048)", "" },
        { "Signed flash range", "Range address: FFFF3000h\nRange size: 1000h (4096)", firstCheck },
        { "Signed flash range", "Range address: FFFF0000h\nRange size: 1000h (4096)", secondCheck },
    };
    REQUIRE(model.rowCount(table) == 4);
    for (int i = 0; i < 4; i++) {
        CAPTURE(i);
        const UModelIndex range = model.index(i, 0, table);
        CHECK(model.type(range) == Types::DirectoryTableEntry);
        CHECK(str(itemSubtypeToUString(model.type(range), model.subtype(range))) == "HP flash range");
        CHECK(str(model.name(range)) == ranges[i].name);
        CHECK(str(model.text(range)) == "");
        CHECK(model.offset(range) == 0x10 + (UINT32)i * 8);
        CHECK(model.fullSize(range) == 8);
        const std::string info = str(model.info(range));
        CHECK(info.find(ranges[i].info) != std::string::npos);
        CHECK(info.find(ranges[i].check) != std::string::npos);
        CHECK((info.find("Signature ") != std::string::npos) == (i >= 2));
    }
}

TEST_CASE("HP's signed range table is an item, and its signatures are checked over every range they cover")
{
    const struct {
        size_t changed; // Offset of a changed byte, or 0
        bool table;
        bool first;
        bool second;
    } cases[] = {
        { 0, true, true, true },        { 0x3010, true, false, true },  { 0x10, true, true, false },
        { 0x4010, true, false, false }, { 0x4A10, true, false, false }, { 0x2241, false, true, true },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string bytes = hpRangeImage(hpControllerFirmware(), hpRangeTableV2());
        if (cases[i].changed != 0)
            bytes[cases[i].changed] ^= 1;
        const UByteArray image = toBytes(bytes);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex item = firstItem(model, Types::DirectoryTable);
        REQUIRE(item.isValid());
        CHECK(model.subtype(item) == Subtypes::HpRangeTable);
        CHECK(model.name(item) == UString("HP signed range table"));
        CHECK(model.base(item) == 0x2000);
        CHECK(model.headerSize(item) == 0x10);
        CHECK(model.bodySize(item) == 0x20);
        CHECK(model.fullSize(item) == 0x678);
        const std::string info = str(model.info(item));
        if (cases[i].table) {
            CHECK(model.text(item) == UString("S95 01.25.00"));
            CHECK(info.find("Version: 2\nPlatform: S95\nBIOS version: 01.25.00\nDate: 12.10.2026\n")
                  != std::string::npos);
        }
        const std::string others = "Signature covers: address FFFF4000h, size 800h\n"
                                   "Signature covers: address FFFF4A00h, size 100h\n"
                                   "Signature covers: address FFFF4800h, size 100h\n"
                                   "Signature covers: address FFFF4900h, size 100h\n";
        const std::string checks[] = {
            "Signature covers: address FFFF3000h, size 1000h\n"
                + others
                + "Signature 1: "
                + (cases[i].first ? "valid" : "invalid"),
            "Signature covers: address FFFF0000h, size 1000h\n"
                + others
                + "Signature 2: "
                + (cases[i].second ? "valid" : "invalid"),
        };
        if (cases[i].changed != 0x2241 && cases[i].changed != 0x10)
            checkHpRangeItems(model, item, checks[0], checks[1]);
        else if (cases[i].changed == 0x2241)
            checkHpRangeItems(model, item, "Signature 1: not verified, the table's signature is invalid",
                              "Signature 2: not verified, the table's signature is invalid");
        const std::vector<Message> messages = parser.getMessages();
        for (size_t j = 0; j < messages.size(); j++) {
            for (int k = 1; k <= 2; k++) {
                if (str(messages[j].text).find("signature " + std::to_string(k) + " of") != std::string::npos)
                    CHECK((model.type(messages[j].index) == Types::DirectoryTableEntry
                           && messages[j].index.row() == 1 + k));
            }
        }
        CHECK(info.find(cases[i].table ? "Table signature: valid" : "Table signature: invalid")
              != std::string::npos);
        CHECK(hasMessage(parser, "HP signed range table has an invalid signature of its own") != cases[i].table);
        // Without a right signature of the table's own, nothing proves the key or the ranges
        CHECK((info.find("Signature 1: valid") != std::string::npos) == (cases[i].table && cases[i].first));
        CHECK((info.find("Signature 2: valid") != std::string::npos) == (cases[i].table && cases[i].second));
        CHECK(hasMessage(parser, "signature 1 of the HP signed range table is invalid") != cases[i].first);
        CHECK(hasMessage(parser, "signature 2 of the HP signed range table is invalid") != cases[i].second);
        if (cases[i].table) {
            const std::vector<COVERAGE_RECORD> coverage = coverageOf(model, item);
            REQUIRE(coverage.size() == 10);
            const UINT32 offsets[] = { 0x3000, 0x4000, 0x4A00, 0x4800, 0x4900 };
            for (size_t j = 0; j < coverage.size(); j++) {
                CHECK(coverage[j].check == CoverageChecks::HpRanges);
                CHECK(coverage[j].group == coverage[j / 5 * 5].group);
                CHECK(coverage[j].offset == (j == 5 ? 0 : offsets[j % 5]));
                const bool valid = j < 5 ? cases[i].first : cases[i].second;
                CHECK(coverage[j].verdict == (valid ? CoverageVerdicts::Valid : CoverageVerdicts::Invalid));
            }
            CHECK(str(parser.getSecurityInfo())
                      .find("Public key: in the controller firmware at base 1000h\nSignature 1 covers:\n"
                            "Address: FFFF3000h Size: 1000h\nAddress: FFFF4000h Size: 800h\n"
                            "Address: FFFF4A00h Size: 100h\nAddress: FFFF4800h Size: 100h\n"
                            "Address: FFFF4900h Size: 100h\nSignature 2 covers:\nAddress: FFFF0000h Size: 1000h\n")
                  != std::string::npos);
        }
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("HP's signed range table of version 1 finds its key in SMSC controller firmware")
{
    // The second signature covers one more range, which no field of the table tells
    const std::string table = hpRangeTable(
        1, { { 0x3000, 0x800 }, { 0, 0x800 }, { 0x3000, 0x1000 }, { 0, 0x1000 } },
        { { 0x38, { 0x4000, 0x800 } }, { 0x48, { 0x4800, 0x100 } }, { 0x50, { 0x4900, 0x100 } } },
        { hpRangesV1Signature1, hpRangesV1Signature2, hpRangesV1TableSignature, hpRangesV1HeaderSignature });
    for (int i = 0; i < 2; i++) {
        CAPTURE(i);
        std::string bytes = hpRangeImage(smscControllerFirmware(), table);
        if (i == 1)
            bytes[0x4910] ^= 1;
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(bytes)) == U_SUCCESS);
        const UModelIndex item = firstItem(model, Types::DirectoryTable);
        REQUIRE(item.isValid());
        const std::string info = str(model.info(item));
        CHECK(info.find("Version: 1\n") != std::string::npos);
        CHECK(info.find("Signature 1: valid") != std::string::npos);
        CHECK(info.find(i == 0 ? "Signature 2: valid" : "Signature 2: invalid") != std::string::npos);
        CHECK(hasMessage(parser, "signature 2 of the HP signed range table is invalid") == (i == 1));
    }
}

TEST_CASE("HP's signed range table is not verified without a key, and only its ranges in the image are")
{
    const std::string whole = hpRangeImage(hpControllerFirmware(), hpRangeTableV2());
    SUBCASE("No controller firmware, so no key")
    {
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(hpRangeImage(std::string(), hpRangeTableV2()))) == U_SUCCESS);
        const UModelIndex item = firstItem(model, Types::DirectoryTable);
        REQUIRE(item.isValid());
        CHECK(str(model.info(item)).find("Signature: not verified, the image doesn't hold the key")
              != std::string::npos);
        checkHpRangeItems(model, item, "Signature 1: not verified, the image doesn't hold the key",
                          "Signature 2: not verified, the image doesn't hold the key");
        CHECK_FALSE(hasMessage(parser, "HP signed range table"));
        CHECK(coverageOf(model, item).empty());
    }
    SUBCASE("No controller firmware, but the last block of one of the tables is the key")
    {
        std::string bytes = hpRangeImage(std::string(), hpRangeTableV2());
        const std::string modulus = bytesOfHex(manifestKeyModulus);
        bytes.replace(0x6578, modulus.size(), std::string(modulus.rbegin(), modulus.rend()));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(bytes)) == U_SUCCESS);
        checkHpRangeItems(model, firstItem(model, Types::DirectoryTable), "Signature 1: valid",
                          "Signature 2: valid");
        CHECK(messageCount(parser, "HP signed range table") == 0);
        CHECK(str(parser.getSecurityInfo())
                  .find("HP signed range table found at base 2000h\nS95 01.25.00\n"
                        "Public key: in the HP signed range table at base 6000h\n")
              != std::string::npos);
    }
    SUBCASE("Data behind the flash image shifts the addresses, but the table stands 1000h before its range")
    {
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(whole + std::string(0x1000, '\xFF'))) == U_SUCCESS);
        const std::string info = str(model.info(firstItem(model, Types::DirectoryTable)));
        CHECK(info.find("Signature 1: valid") != std::string::npos);
        CHECK(info.find("Signature 2: valid") != std::string::npos);
        // They are shown as the table gives them
        std::string security = str(parser.getSecurityInfo());
        security = security.substr(0, security.find("HP signed range table found at base 6000h"));
        CHECK(security.find("Signature 1 covers:\nAddress: FFFF3000h Size: 1000h\nAddress: FFFF4000h Size: 800h\n")
              != std::string::npos);
        CHECK(security.find("Signature 2 covers:\nAddress: FFFF0000h Size: 1000h\nAddress: FFFF4000h Size: 800h\n")
              != std::string::npos);
    }
    SUBCASE("The second range lies in front of the image")
    {
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(whole.substr(0x1000))) == U_SUCCESS);
        const std::string info = str(model.info(firstItem(model, Types::DirectoryTable)));
        CHECK(info.find("Signature 1: valid") != std::string::npos);
        CHECK(info.find("Signature 2: not verified, a range lies outside of the image") != std::string::npos);
        CHECK_FALSE(hasMessage(parser, "signature 2 of the HP signed range table is invalid"));
    }
}

TEST_CASE("A signed range without the table in front of it isn't in the image, but one right behind its table is")
{
    for (int i = 0; i < 2; i++) {
        CAPTURE(i);
        std::string bytes = hpRangeImage(hpControllerFirmware(), hpRangeTableV2(), false);
        bytes[i == 0 ? 0x10 : 0x3010] ^= 1;
        // A table with other ranges is no second copy
        const std::string other = hpRangeTable(2, { { 0x7000, 0x800 }, { 0, 0 }, { 0x7000, 0x1000 }, { 0, 0 } },
                                               { { 0x49, { 0xF000, 0x1000 } } }, { NULL, NULL, NULL, NULL });
        bytes.replace(0x6000, other.size(), other);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(bytes)) == U_SUCCESS);
        const UModelIndex item = firstItem(model, Types::DirectoryTable);
        const std::string info = str(model.info(item));
        CHECK(info.find(i == 0 ? "Signature 1: valid" : "Signature 1: invalid") != std::string::npos);
        CHECK(info.find(i == 0 ? "Signature 2: not verified, the image doesn't hold this copy"
                               : "Signature 2: valid")
              != std::string::npos);
        CHECK(hasMessage(parser, "of the HP signed range table is invalid") == (i == 1));
        CHECK(coverageOf(model, item).size() == (i == 0 ? 5 : 10));
    }
}

TEST_CASE("A signed range with another table inside covers two volumes, and a mismatch there gives no message")
{
    const std::string table = hpRangeTable(
        2, { { 0x3000, 0x1800 }, { 0, 0 }, { 0x3000, 0x1800 }, { 0, 0 } }, { { 0x49, { 0xF000, 0x1000 } } },
        { hpRangesSplitSignature1, NULL, hpRangesSplitTableSignature, hpRangesSplitHeaderSignature });
    std::string first(0x1000, '\x11');
    std::string other(0x800, '\x66');
    put(first, 0x20, first.size(), 8);
    first.replace(0x28, 4, "_FVH");
    put(other, 0x20, other.size(), 8);
    other.replace(0x28, 4, "_FVH");
    std::string bytes = hpRangeImage(hpControllerFirmware(), table);
    bytes.replace(0x3000, first.size(), first);
    bytes.replace(0x4000, 0x1000, std::string(0x1000, '\xFF'));
    bytes.replace(0x4000, table.size(), table);
    bytes.replace(0x7000, other.size(), other);
    for (int i = 0; i < 2; i++) {
        CAPTURE(i);
        if (i == 1)
            bytes[0x7100] ^= 1;
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(bytes)) == U_SUCCESS);
        const UModelIndex item = firstItem(model, Types::DirectoryTable);
        const std::string info = str(model.info(item));
        CHECK(info.find(i == 0 ? "Signature 1: valid"
                               : "Signature 1: invalid, another table lies inside the signed range")
              != std::string::npos);
        // Two of its ranges aren't used, and the signature covers less than the range it is for
        CHECK(str(model.name(model.index(1, 0, item))) == "Unused flash range");
        CHECK(str(model.info(model.index(1, 0, item))).find("Range address: FFFFFFFFh\nRange size: 0h (0)")
              != std::string::npos);
        CHECK(str(model.info(model.index(2, 0, item))).find("Range address: FFFF3000h\nRange size: 1800h (6144)\n")
              != std::string::npos);
        CHECK(str(model.info(model.index(2, 0, item)))
                  .find(i == 0 ? "Signature covers: address FFFF3000h, size 1000h\n"
                                 "Signature covers: address FFFF7000h, size 800h\n"
                               : "Signature covers: address FFFF3000h, size 1800h\n")
              != std::string::npos);
        CHECK(str(model.name(model.index(3, 0, item))) == "Unused flash range");
        CHECK(info.find("Signature 2") == std::string::npos);
        CHECK_FALSE(hasMessage(parser, "of the HP signed range table is invalid"));
    }
}

TEST_CASE("Data that only starts like HP's signed range table stays padding")
{
    const struct {
        size_t offset;
        UINT32 value;
    } changes[] = {
        { 0x4, 0 }, { 0x4, 4 }, { 0x4, 3 }, { 0x8, 1 }, { 0xC, 0x180 }, { 0x230, 0x144 }, { 0x234, 0 }
    };
    for (size_t i = 0; i < sizeof(changes) / sizeof(changes[0]); i++) {
        CAPTURE(i);
        std::string table = hpRangeTableV2();
        put(table, changes[i].offset, changes[i].value, 4);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(hpRangeImage(hpControllerFirmware(), table))) == U_SUCCESS);
        CHECK_FALSE(firstItem(model, Types::DirectoryTable).isValid());
    }
}

TEST_CASE("The start of HP controller firmware without a block that fits stays padding")
{
    std::string cases[5];
    for (int i = 0; i < 5; i++)
        cases[i] = hpControllerFirmware();
    put(cases[0], 4, 0x12345678, 4);     // A type no controller uses
    put(cases[1], 0x314, 0x8000, 4);     // Code larger than the data
    put(cases[2], 0x314, 0, 4);          // No code
    put(cases[3], 0x31C, 0xFFFFFFFF, 4); // Sizes whose sum doesn't fit 32 bits
    cases[4].resize(0x318);              // The data ends in the load table
    for (int i = 0; i < 5; i++) {
        CAPTURE(i);
        const UByteArray image = toBytes(ffsVolume(std::vector<std::string>(), 0x1000) + cases[i]);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(countItems(model, Types::ControllerFirmware) == 0);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

// A signed block of Intel's platform firmware resilience: the header with the hash of the content, the tag of the
// block with the keys and signatures, and the content at 400h
static std::string pfrBlock(const UINT32 type, const std::string & content)
{
    std::string block(0x400, '\0');
    put(block, 0x00, 0xB6EAFD19, 4);
    put(block, 0x04, content.size(), 4);
    put(block, 0x08, type, 4);
    sha384(content.data(), (unsigned long)content.size(), reinterpret_cast<UINT8*>(&block[0x30]));
    put(block, 0x80, 0xF27F28D7, 4);
    return block + content;
}

TEST_CASE("Intel's signed firmware resilience blocks are items with their content as the subtype")
{
    const std::string volume = ffsVolume(std::vector<std::string>(), 0x1000);
    const std::string platform = std::string("\x1D\xCE\xB3\x02\x03\x00\x02\x21", 8) + std::string(0xF8, '\xFF');
    const std::string volumes =
        std::string("\xD4\xC2\xE7\xA8\x00\x00\x01\x00\x00\x00\x02\x00", 12) + std::string(0xF4, '\xFF');
    const struct {
        std::string block;
        const char* subtype;
        const char* info;
    } cases[] = {
        { pfrBlock(1, platform), "Platform firmware manifest",
          "Content: Platform firmware manifest\nContent type: 1h\n"
          "Content SHA-256 hash: not set\nContent SHA-384 hash: valid\n"
          "SVN: 3\nRevision: 2.33" },
        { pfrBlock(1, volumes), "Firmware volume manifest",
          "Content: Firmware volume manifest\nContent type: 1h\n"
          "Content SHA-256 hash: not set\nContent SHA-384 hash: valid\n"
          "SVN: 0\nRevision: 1.0\n"
          "Volume type: 2h" },
        { pfrBlock(6, std::string(0x100, 'a')), "Attestation firmware manifest",
          "Content: Attestation firmware manifest\nContent type: 6h\n"
          "Content SHA-256 hash: not set\nContent SHA-384 hash: valid" },
        // The pages of an update capsule are packed, so the volume in this one isn't parsed
        { pfrBlock(2, volume), "PCH update capsule",
          "Content: PCH update capsule\nContent type: 2h\n"
          "Content SHA-256 hash: not set\nContent SHA-384 hash: valid" },
        // Blocks of type 0 hold other firmware
        { pfrBlock(0, volume), "Unknown",
          "Content type: 0h\nContent SHA-256 hash: not set\nContent SHA-384 hash: valid" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = toBytes(std::string(0x40, '\xFF') + cases[i].block + std::string(0x40, '\xFF'));
        TreeModel model;
        FfsParser parser(&model);
        (void)parser.parse(image);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const UModelIndex block = firstItem(model, Types::PfrBlock);
        REQUIRE(block.isValid());
        CHECK(model.offset(block) == 0x40);
        CHECK(model.headerSize(block) == (i < 2 ? 0x420 : 0x400));
        CHECK(model.fullSize(block) == cases[i].block.size());
        CHECK(str(model.name(block)) == "Intel PFR block");
        CHECK(str(itemSubtypeToUString(Types::PfrBlock, model.subtype(block))) == cases[i].subtype);
        CHECK(str(model.text(block)) == "");
        CHECK(str(model.info(block)).find(cases[i].info) != std::string::npos);
        CHECK(countItems(model, Types::Volume) == (i == 4 ? 1 : 0));
    }

    // A manifest of nothing but ranges, of which the first ones are read
    {
        const std::string range = std::string("\x01\x03", 2) + std::string(0xE, '\0');
        std::string content = platform.substr(0, 0x20);
        for (int i = 0; i < 300; i++)
            content += range;
        TreeModel model;
        FfsParser parser(&model);
        (void)parser.parse(toBytes(std::string(0x40, '\xFF') + pfrBlock(1, content)));
        const UModelIndex block = firstItem(model, Types::PfrBlock);
        REQUIRE(block.isValid());
        CHECK(str(model.info(block)).find("Range count: 256\n") != std::string::npos);
    }

    // Changed content fails the check, and a first tag alone, or a block running past the data, is no block
    std::string changed = cases[0].block;
    changed[0x4F0] = 'b';
    std::string untagged = cases[0].block;
    untagged[0x80]++;
    const std::string others[] = { changed, untagged, cases[0].block.substr(0, 0x4F0) };
    for (size_t i = 0; i < 3; i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        (void)parser.parse(toBytes(std::string(0x40, '\xFF') + others[i]));
        const UModelIndex block = firstItem(model, Types::PfrBlock);
        REQUIRE(block.isValid() == (i == 0));
        if (i == 0)
            CHECK(str(model.info(block)).find("Content SHA-384 hash: invalid") != std::string::npos);
    }
}

// What the certificate of a device has to say about it: the extension of TCG's DICE with its vendor, model,
// version, security version, layer and the SHA-384 hash of its firmware
static const std::string deviceFirmwareHash(48, '\x5A');
static std::string deviceCertificateInfo()
{
    return bytesOfHex("0606678105050401"
                      "0101FF"
                      "047D"
                      "307B"
                      "3079"
                      "8004")
        + "ACME"
        + bytesOfHex("8107")
        + "Model 1"
        + bytesOfHex("8210")
        + "0123456789ABCDEF"
        + bytesOfHex("830103"
                     "840101"
                     "A63F"
                     "303D"
                     "0609608648016503040202"
                     "0430")
        + deviceFirmwareHash
        + bytesOfHex("890F")
        + "Firmware Digest";
}

static std::string pfrMeasurement(const UINT8 index, const UINT8 kind, const std::string & value,
                                  const UINT8 possible = 1)
{
    std::string measurement(8, '\0');
    put(measurement, 0, possible, 1);
    put(measurement, 4, index, 1);
    put(measurement, 5, kind, 1);
    put(measurement, 6, value.size() / possible, 2);
    return measurement + value;
}

// The manifest of a device with a 384-bit key: its fields, the data of its certificate and its measurements
static std::string attestationManifest(const std::string & certificate,
                                       const std::vector<std::string> & measurements)
{
    std::string manifest(0xBC, '\0');
    put(manifest, 0x2E, 2, 1);          // Bus
    put(manifest, 0x2F, 0x10, 1);       // Address
    put(manifest, 0x30, 6, 1);          // I3C
    put(manifest, 0x38, 0x08F07B47, 4); // Curve
    put(manifest, 0xBA, certificate.size(), 2);
    manifest += certificate;
    std::string count(4, '\0');
    put(count, 0, measurements.size(), 1);
    manifest += count;
    for (size_t i = 0; i < measurements.size(); i++)
        manifest += measurements[i];
    return manifest + std::string(0x40, '\xFF');
}

TEST_CASE("Each measurement in a firmware resilience attestation manifest is an item")
{
    const std::string digest(48, '\xA1');
    const std::string raw(32, '\xB2');
    std::vector<std::string> measurements;
    measurements.push_back(pfrMeasurement(1, 0x01, digest));
    measurements.push_back(pfrMeasurement(4, 0x83, raw));
    measurements.push_back(pfrMeasurement(5, 0x00, digest + std::string(48, '\xC3'), 2));
    measurements.push_back(pfrMeasurement(0xFF, 0x84, deviceCertificateInfo()));
    measurements.push_back(pfrMeasurement(6, 0x7E, std::string(0x50, '\xD4')));
    const struct {
        const char* name;
        std::string info;
    } items[] = {
        { "Mutable firmware",
          "Index: 1h\nKind: 1h (hash)\nValue size: 30h (48)\nValue: " + str(hexBytes(digest)) },
        { "Firmware configuration",
          "Index: 4h\nKind: 83h (raw data)\nValue size: 20h (32)\nValue: " + str(hexBytes(raw)) },
        { "Immutable ROM",
          "Index: 5h\nKind: 0h (hash)\nValue size: 30h (48)\nValue: "
              + str(hexBytes(digest))
              + "\nValue: "
              + str(hexBytes(std::string(48, '\xC3'))) },
        { "Measurement manifest",
          "Index: FFh\nKind: 84h (raw data)\nValue size: 8Ah (138)\nVendor: ACME\nModel: Model 1\n"
          "Version: 0123456789ABCDEF\nFirmware SVN: 3\nFirmware SHA-384 hash: "
              + str(hexBytes(deviceFirmwareHash)) },
        // A value of a kind nobody has defined, too long to show
        { "Unknown measurement", "Index: 6h\nKind: 7Eh (hash)\nValue size: 50h (80)" },
    };
    const std::string certificate = deviceCertificateInfo();
    const std::string manifest = attestationManifest(certificate, measurements);
    const UByteArray image = toBytes(std::string(0x40, '\xFF') + pfrBlock(6, manifest));
    TreeModel model;
    FfsParser parser(&model);
    (void)parser.parse(image);
    CHECK(ParserInvariants(&model).verify(image).empty());
    const UModelIndex block = firstItem(model, Types::PfrBlock);
    REQUIRE(block.isValid());
    CHECK(model.headerSize(block) == 0x400 + 0xBC + certificate.size() + 4);
    CHECK(str(model.info(block))
              .find("Content: Attestation firmware manifest\nContent type: 6h\n"
                    "Content SHA-256 hash: not set\nContent SHA-384 hash: valid\n"
                    "Bus: 2\n"
                    "Device address: 10h\nConnection: 6h (I3C)\nKey curve: P-384\nVendor: ACME\nModel: Model 1\n"
                    "Version: 0123456789ABCDEF\nFirmware SVN: 3\nFirmware SHA-384 hash: "
                    + str(hexBytes(deviceFirmwareHash))
                    + "\nMeasurement count: 5")
          != std::string::npos);
    const int count = sizeof(items) / sizeof(items[0]);
    REQUIRE(model.rowCount(block) == count + 1);
    for (int i = 0; i < count; i++) {
        CAPTURE(i);
        const UModelIndex item = model.index(i, 0, block);
        CHECK(str(itemTypeToUString(model.type(item))) == "PFR block entry");
        CHECK(str(itemSubtypeToUString(model.type(item), model.subtype(item))) == "Measurement");
        CHECK(str(model.name(item)) == items[i].name);
        CHECK(str(model.text(item)) == "");
        CHECK(model.headerSize(item) == 8);
        CHECK(model.bodySize(item) == measurements[i].size() - 8);
        CHECK(str(model.info(item)).find(items[i].info) != std::string::npos);
    }
    CHECK(model.type(model.index(count, 0, block)) == Types::Padding);
}

TEST_CASE("A firmware resilience attestation manifest whose fields don't fit isn't split")
{
    const std::vector<std::string> one(1, pfrMeasurement(1, 1, std::string(48, 'a')));
    const std::string certificate = deviceCertificateInfo();
    const std::string valid = attestationManifest(certificate, one);
    const size_t measurement = 0xBC + certificate.size() + 4;
    std::string cases[7];
    for (int i = 0; i < 7; i++)
        cases[i] = valid;
    put(cases[0], 0x38, 0xC7B88C74, 4);        // A curve whose key has another size
    put(cases[1], 0xBA, 0xFFFF, 2);            // Certificate data past the end
    put(cases[2], measurement - 4, 2, 1);      // More measurements than there are
    put(cases[3], measurement + 6, 0xFFFF, 2); // A value past the end
    put(cases[4], measurement, 0, 1);          // No value
    put(cases[5], measurement + 6, 0, 2);      // A value without bytes
    cases[6] = valid.substr(0, 0xB0);          // The data ends in the fields
    for (int i = 0; i < 7; i++) {
        CAPTURE(i);
        const UByteArray image = toBytes(std::string(0x40, '\xFF') + pfrBlock(6, cases[i]));
        TreeModel model;
        FfsParser parser(&model);
        (void)parser.parse(image);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const UModelIndex block = firstItem(model, Types::PfrBlock);
        REQUIRE(block.isValid());
        CHECK(model.headerSize(block) == 0x400);
        CHECK_FALSE(firstItem(model, Types::PfrBlockEntry).isValid());
        CHECK(str(model.info(block)).find("Vendor") == std::string::npos);
    }

    // Certificate data that isn't what TCG defines is left out, also when it is cut at any byte
    for (size_t size = 0; size < certificate.size(); size++) {
        CAPTURE(size);
        const UByteArray image = toBytes(std::string(0x40, '\xFF')
                                         + pfrBlock(6, attestationManifest(certificate.substr(0, size), one)));
        TreeModel model;
        FfsParser parser(&model);
        (void)parser.parse(image);
        CHECK(countItems(model, Types::PfrBlockEntry) == 1);
        const UModelIndex block = firstItem(model, Types::PfrBlock);
        CHECK(str(model.info(block)).find("Vendor") == std::string::npos);
    }
}

TEST_CASE("Each content hash that a firmware resilience block has is verified")
{
    const std::string content(0x100, 'a');
    UINT8 hash[SHA256_HASH_SIZE];
    sha256(content.data(), (unsigned long)content.size(), hash);
    const std::string right(reinterpret_cast<const char*>(hash), sizeof(hash));
    const std::string none(SHA384_HASH_SIZE, '\0');
    std::string cases[4];
    for (int i = 0; i < 4; i++)
        cases[i] = pfrBlock(7, content);
    cases[1].replace(0x10, right.size(), right);
    cases[2].replace(0x10, right.size(), std::string(right.size(), 'x'));
    cases[3].replace(0x30, none.size(), none);
    const char* const results[] = {
        "Content SHA-256 hash: not set\nContent SHA-384 hash: valid",
        "Content SHA-256 hash: valid\nContent SHA-384 hash: valid",
        "Content SHA-256 hash: invalid\nContent SHA-384 hash: valid",
        "Content SHA-256 hash: not set\nContent SHA-384 hash: not set",
    };
    for (int i = 0; i < 4; i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        (void)parser.parse(toBytes(std::string(0x40, '\xFF') + cases[i]));
        const UModelIndex block = firstItem(model, Types::PfrBlock);
        REQUIRE(block.isValid());
        CHECK(str(model.info(block)).find(results[i]) != std::string::npos);
        CHECK(hasMessage(parser, "content hash of the Intel PFR block is invalid") == (i == 2));
        CHECK(hasMessage(parser, "Intel PFR block has no content hash") == (i == 3));
    }
}

// A platform's manifest with the hashes of two flash ranges and the places of the manifests of two volumes
static std::string platformManifest(const std::string & flash, const UINT32 firstPlace, const UINT32 secondPlace)
{
    std::string content = std::string("\x1D\xCE\xB3\x02\x03\x00\x02\x21", 8) + std::string(0x18, '\xFF');
    for (UINT32 i = 0; i < 2; i++) {
        std::string range(0x10, '\0');
        range[0] = 1;
        range[1] = 1;
        range[2] = 2;
        put(range, 0x8, i * 0x1000, 4);
        put(range, 0xC, (i + 1) * 0x1000, 4);
        UINT8 hash[SHA384_HASH_SIZE];
        sha384(flash.data() + i * 0x1000, 0x1000, hash);
        content += range + std::string(reinterpret_cast<const char*>(hash), sizeof(hash));
    }
    for (UINT32 i = 0; i < 2; i++) {
        std::string place(0xC, '\0');
        place[0] = 3;
        place[1] = (char)(i + 1);
        put(place, 8, i == 0 ? firstPlace : secondPlace, 4);
        content += place;
    }
    return content + std::string(0x40, '\xFF');
}

TEST_CASE("The places in the manifests tell where the flash starts in an image without its descriptor")
{
    const std::string data = std::string(0x1000, '\x5A') + std::string(0x1000, '\x5B');
    const struct {
        UINT32 secondPlace;
        size_t manifests; // How many manifests of volumes are in the image
        size_t cut;       // Bytes of the flash left out of the image
        size_t added;     // Bytes in front of the flash
        const char* first;
        const char* second;
        const char* block;
        const char* warning; // Or NULL
    } cases[] = {
        { 0x4000, 2, 0, 0, "Hash: valid", "Hash: valid", "Flash ranges: valid", NULL },
        { 0x4000, 2, 0, 0x800, "Hash: valid", "Hash: valid", "Flash ranges: valid", NULL },
        { 0x4000, 1, 0, 0, "Hash: valid", "Hash: valid", "Flash ranges: valid", NULL },
        { 0x4000, 2, 0x1000, 0, "Hash: not verified, the image doesn't hold the range", "Hash: valid",
          "Flash ranges: valid, 1 not verified", NULL },
        { 0x4000, 2, 0x2000, 0, "Hash: not verified, the image doesn't hold the range",
          "Hash: not verified, the image doesn't hold the range",
          "Flash ranges: not verified, the image doesn't hold them",
          "flash ranges of the Intel PFR manifests are not verified, the image doesn't hold them" },
        // Manifests that tell different places, and none to compare with
        { 0x5000, 2, 0, 0, "Hash: not verified, the flash start isn't known",
          "Hash: not verified, the flash start isn't known",
          "Flash ranges: not verified, the flash start isn't known",
          "flash ranges of the Intel PFR manifests are not verified, the flash start isn't known" },
        { 0x4000, 0, 0, 0, "Hash: not verified, the flash start isn't known",
          "Hash: not verified, the flash start isn't known",
          "Flash ranges: not verified, the flash start isn't known",
          "flash ranges of the Intel PFR manifests are not verified, the flash start isn't known" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string flash = data + pfrBlock(1, platformManifest(data, 0x3000, cases[i].secondPlace));
        for (size_t j = 0; j < 2; j++) {
            flash.resize(0x3000 + j * 0x1000, '\xFF');
            std::string volume =
                std::string("\xD4\xC2\xE7\xA8\x00\x00\x01\x00\x00\x00", 10) + std::string(0x40, '\xFF');
            put(volume, 10, j + 1, 2);
            if (j < cases[i].manifests)
                flash += pfrBlock(1, volume);
        }
        flash.resize(0x5000, '\xFF');
        flash += ffsVolume(std::vector<std::string>(), 0x1000);
        const UByteArray image = toBytes(std::string(cases[i].added, '\xFF') + flash.substr(cases[i].cut));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const UModelIndex block = firstItem(model, Types::PfrBlock);
        REQUIRE(block.isValid());
        CHECK((str(model.info(block)) + "\n").find(std::string(cases[i].block) + "\n") != std::string::npos);
        CHECK((str(model.info(model.index(0, 0, block))) + "\n").find(std::string(cases[i].first) + "\n")
              != std::string::npos);
        CHECK((str(model.info(model.index(1, 0, block))) + "\n").find(std::string(cases[i].second) + "\n")
              != std::string::npos);
        CHECK(hasMessage(parser, "flash range") == (cases[i].warning != NULL));
        CHECK((cases[i].warning == NULL || hasMessage(parser, cases[i].warning)));
    }
}

TEST_CASE("A part of a firmware resilience manifest that can't be read is an error")
{
    const std::string header = std::string("\x1D\xCE\xB3\x02\x03\x00\x02\x21", 8) + std::string(0x18, '\xFF');
    const std::string rule = std::string("\x02\0\0\0\0\x03\x01\x60", 8) + std::string(32, '\xFF');
    std::string rules;
    for (int i = 0; i < 257; i++)
        rules += rule;
    std::string otherCurve = attestationManifest(std::string(), std::vector<std::string>(1, "\x01"));
    put(otherCurve, 0x38, 0xC7B88C74, 4);
    const struct {
        UINT32 type;
        std::string content;
        int items;
        const char* message; // Or NULL
    } cases[] = {
        { 1, header + rule + std::string(0x40, '\xFF'), 1, NULL },
        { 1, header + rule, 1, NULL },
        { 1, header + rule + "\x07" + std::string(0x40, '\xFF'), 1,
          "definition of type 7h in the Intel PFR manifest can't be read, the rest of the manifest is left out" },
        { 1, header + rule + rule.substr(0, 0x10), 1, "definition of type 2h in the Intel PFR manifest" },
        { 1, header + rule + "\xFF" + rule, 1, "definition of type FFh in the Intel PFR manifest" },
        { 1, header + rules, 256, "definition of type 2h in the Intel PFR manifest" },
        { 6, otherCurve, 0, "Intel PFR attestation manifest can't be read" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        (void)parser.parse(toBytes(std::string(0x40, '\xFF') + pfrBlock(cases[i].type, cases[i].content)));
        CHECK(countItems(model, Types::PfrBlockEntry) == cases[i].items);
        CHECK(hasMessage(parser, "can't be read") == (cases[i].message != NULL));
        CHECK((cases[i].message == NULL || hasMessage(parser, cases[i].message)));
        CHECK(hasMessage(parser, "please report") == (cases[i].message != NULL));
    }
}

TEST_CASE("The blank rest of the flash page a firmware resilience block ends in is its alignment")
{
    const std::string volume = ffsVolume(std::vector<std::string>(), 0x1000);
    const std::string block = pfrBlock(6, std::string(0x100, 'a'));
    std::string used(0xB00, '\xFF');
    used[0xAFF] = '\0';
    const struct {
        std::string data; // Behind the volume
        UINT32 alignment;
        UINT32 padding; // Size of the padding behind the first block, or 0
        int blocks;
    } cases[] = {
        { block + std::string(0xB00, '\xFF') + block, 0xB00, 0, 2 },
        { block + std::string(0x2B00, '\xFF'), 0xB00, 0x2000, 1 },
        // A block that fills its page, one with other data behind it, and ones whose page ends after the data
        { pfrBlock(6, std::string(0xC00, 'a')) + block, 0, 0, 2 },
        { block + used + block, 0, 0xB00, 2 },
        { block + std::string(0xA00, '\xFF'), 0, 0xA00, 1 },
        { block, 0, 0, 1 },
        // A block that doesn't start at a page
        { std::string(0x80, '\xFF') + block + std::string(0xA80, '\xFF') + block, 0, 0xA80, 2 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = toBytes(volume + cases[i].data);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK(countItems(model, Types::PfrBlock) == cases[i].blocks);
        const UModelIndex first = firstItem(model, Types::PfrBlock);
        REQUIRE(first.isValid());
        CHECK(model.alignmentBytes(first).size() == cases[i].alignment);
        const UModelIndex next = model.index(first.row() + 1, 0, model.parent(first));
        const bool padding = next.isValid() && model.type(next) == Types::Padding;
        CHECK((padding ? model.fullSize(next) : 0) == cases[i].padding);
    }
}

// ITE controller firmware for the 8051: the reset vector, the marker at 40h with the name behind it, and code
static std::string iteFirmware(const std::string & name, const size_t size)
{
    std::string firmware(size, '\x5E');
    put(firmware, 0, 0x200002, 3);
    const std::string marker = bytesOfHex("A5A5A5A5A5A5A510") + bytesOfHex("85125A5AAA005555");
    firmware.replace(0x40, 0x40, (marker + name + std::string(0x30, '\0')).substr(0, 0x40));
    return firmware;
}

// The same for newer firmware, which starts with a table of jumps and has the marker at 80h
static std::string iteFirmwareWithJumpTable(const std::string & name, const size_t size)
{
    std::string firmware = std::string(0x40, '\0') + iteFirmware(name, size - 0x40);
    for (size_t i = 0; i < 26; i++)
        put(firmware, i * 4, 0x1C0048, 4);
    return firmware;
}

static UByteArray imageWithControllerFirmware(const std::string & area)
{
    return toBytes(area
                   + std::string((0x1000 - area.size() % 0x1000) % 0x1000, '\xFF')
                   + ffsVolume(std::vector<std::string>(), 0x1000));
}

// The public key of EDK2's test key for ECDSA P-256, and signatures of the parts of the block below made with it.
// All numbers are big-endian
static const char pfrTestKey[] =
    "11A40665B6796E72B6D8098492861109DEEAD00C60F18AFF7CDECEEC07BAA5B8D517E562332D88B19AE6F309430EA9F7"
    "3CE920BABDB13C03891E2AFF6E08FF2E";
static const char pfrTestKeySignature[] =
    "4E4C528B60C1B3206A255491363733BBDAFD6054DF37128801589A8CF804C177FE019570B6B82A1EFEC39DAEA2909198"
    "69DF2125AA1949B9CA8C52AD8CE061D2";
static const char pfrTestHeaderSignature[] =
    "877E095C73270B3D41FF7D0CF6CED468F1F80615AFD2398E1C34E26576FB27CDEB883F1BCCF88AEB5ED44CAC37C55631"
    "052296263DC1E61F3494B117FF843885";

// Two numbers of 32 bytes, each in a field of 48
static std::string pfrNumbers(const char* hex)
{
    const std::string numbers = bytesOfHex(hex);
    return numbers.substr(0, 32) + std::string(16, '\0') + numbers.substr(32) + std::string(16, '\0');
}

// A manifest of a platform with a SHA-384 hash of the ME region, a SHA-256 hash of the volume behind it and a
// range without a hash, in a block whose root key and signing key are the same one
static std::string signedPfrBlock(const std::string & image)
{
    std::string content = std::string("\x1D\xCE\xB3\x02\x03\x00\x02\x21", 8) + std::string(0x18, '\xFF');
    for (UINT32 i = 1; i <= 3; i++) {
        std::string range(0x10, '\0');
        range[0] = 1;
        range[1] = i == 1 ? 0x1D : i == 2 ? (char)0x9F : 0x03;
        range[2] = i == 1 ? 2 : i == 2 ? 1 : 0;
        put(range, 0x8, i * 0x1000, 4);
        put(range, 0xC, (i + 1) * 0x1000, 4);
        UINT8 hash[SHA384_HASH_SIZE];
        if (i == 1)
            sha384(image.data() + 0x1000, 0x1000, hash);
        else
            sha256(image.data() + 0x2000, 0x1000, hash);
        content += range;
        if (i != 3)
            content +=
                std::string(reinterpret_cast<const char*>(hash), i == 1 ? SHA384_HASH_SIZE : SHA256_HASH_SIZE);
    }
    // A rule for a bus, the address of a volume's manifest, the capabilities of a volume and the address of the
    // attestation manifest
    content += std::string("\x02\0\0\0\0\x03\x01\x60", 8) + std::string(32, '\xFF');
    std::string volumeManifest("\x03\x02", 2);
    volumeManifest.resize(12, '\0');
    put(volumeManifest, 8, 0x3000, 4);
    std::string capabilities("\x04\0\0\x01\x40", 5);
    capabilities.resize(64, '\0');
    put(capabilities, 6, 0x12, 4);
    put(capabilities, 10, 0x34, 4);
    put(capabilities, 14, 1, 4);
    std::string attestation(56, '\0');
    attestation[0] = 5;
    put(attestation, 48, 0x1000, 4);
    put(attestation, 52, 0x4000, 4);
    content += volumeManifest + capabilities + attestation;
    content.resize(0x180, '\xFF');

    std::string block = pfrBlock(1, content);
    std::string key(0x10, '\0');
    put(key, 0x0, 0xA757A046, 4);
    put(key, 0x4, 0xC7B88C74, 4);
    put(key, 0x8, 0x23, 4);
    put(key, 0xC, 2, 4);
    key += pfrNumbers(pfrTestKey) + std::string(20, '\0');
    std::string type(4, '\0');
    put(type, 0, 0xDE64437D, 4);
    block.replace(0x90, key.size(), key);
    put(key, 0x0, 0x14711C2F, 4);
    block.replace(0x114, key.size(), key);
    block.replace(0x198, 0x64, type + pfrNumbers(pfrTestKeySignature));
    put(block, 0x1FC, 0x15364367, 4);
    block.replace(0x200, 0x64, type + pfrNumbers(pfrTestHeaderSignature));
    return block;
}

TEST_CASE("The signatures of Intel's firmware resilience blocks and the flash ranges in them are checked")
{
    std::vector<std::vector<UINT16>> regions;
    regions.push_back(region(0, 0, 0));
    regions.push_back(region(2, 1, 1));
    regions.push_back(region(1, 2, 3));
    std::string valid = intelDescriptor(regions)
        + std::string(0x1000, '\x5A')
        + ffsVolume(std::vector<std::string>(), 0x1000)
        + std::string(0x1000, '\xFF');
    valid.replace(0x3000, 0x580, signedPfrBlock(valid));
    const struct {
        size_t changed; // Offset of a changed byte, or 0
        const char* info;
        const char* message; // Or NULL
        int verdicts[2];     // Of the two hashes
    } cases[] = {
        { 0, "Range count: 3\nSignature: valid\nFlash ranges: valid\n", NULL, { 1, 1 } },
        { 0x1010,
          "Signature: valid\nFlash ranges: invalid\n",
          "flash range 1000h-2000h in the Intel PFR block has an invalid hash",
          { 2, 1 } },
        { 0x2FFF,
          "Signature: valid\nFlash ranges: invalid\n",
          "flash range 2000h-3000h in the Intel PFR block has an invalid hash",
          { 1, 2 } },
        { 0x3062,
          "Signature: invalid\nFlash ranges: valid\n",
          "signature of the Intel PFR block header is invalid",
          { 1, 1 } },
        { 0x311C,
          "Signature: invalid\nFlash ranges: valid\n",
          "signature of the signing key in the Intel PFR block is invalid",
          { 1, 1 } },
        { 0x3094,
          "Signature: not verified, how the keys are stored isn't known\nFlash ranges: valid\n",
          NULL,
          { 1, 1 } },
        { 0x357F, "Content SHA-384 hash: invalid\n", "content hash of the Intel PFR block is invalid", { 1, 1 } },
        // Without a descriptor, the start of the flash isn't known
        { 0x10,
          "Signature: valid\nFlash ranges: not verified, the flash start isn't known\n",
          "flash ranges of the Intel PFR manifests are not verified, the flash start isn't known",
          { 0, 0 } },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string bytes = valid;
        if (cases[i].changed != 0)
            bytes[cases[i].changed] ^= 1;
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(bytes)) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(toBytes(bytes)).empty());
        const UModelIndex block = firstItem(model, Types::PfrBlock);
        REQUIRE(block.isValid());
        CHECK(model.base(block) == 0x3000);
        CHECK(model.headerSize(block) == 0x420);
        const bool checked = cases[i].verdicts[0] != 0;
        const std::string sha384 = std::string("Hash: ")
            + (!checked                                              ? "not verified, the flash start isn't known"
                   : cases[i].verdicts[0] == CoverageVerdicts::Valid ? "valid"
                                                                     : "invalid")
            + "\n";
        const std::string sha256 = std::string("Hash: ")
            + (!checked                                              ? "not verified, the flash start isn't known"
                   : cases[i].verdicts[1] == CoverageVerdicts::Valid ? "valid"
                                                                     : "invalid")
            + "\n";
        const struct {
            UINT32 size;
            const char* name;
            std::string start; // Of the lines for the fields of the item
            std::string end;
        } items[] = {
            { 0x40, "Flash range",
              "Range offset: 1000h\nRange size: 1000h (4096)\n"
              "Protection: 1Dh (read, recovery 1, recovery 2, recovery 3)\nSHA-384 hash: ",
              sha384 },
            { 0x30, "Flash range",
              "Range offset: 2000h\nRange size: 1000h (4096)\n"
              "Protection: 9Fh (read, write, recovery 1, recovery 2, recovery 3, unknown 80h)\nSHA-256 hash: ",
              sha256 },
            { 0x10, "Flash range",
              "Range offset: 3000h\nRange size: 1000h (4096)\nProtection: 03h (read, write)\n", "" },
            { 0x28, "SMBus rule", "Bus: 3\nRule: 1\nDevice address: 60h\nAllowed commands: all\n", "" },
            { 0x0C, "Firmware volume manifest address", "Volume type: 2h\nManifest offset: 3000h\n", "" },
            { 0x40, "Firmware volume capabilities",
              "Revision: 1\nPackage version: 12h\nLayout ID: 34h\nUpdate action: 1h (reboot)\n", "" },
            { 0x38, "Attestation firmware manifest address",
              "Device address: 0h\nManifest offset: 4000h\nManifest size: 1000h (4096)\n", "" },
        };
        UINT32 offset = 0x420;
        const int count = sizeof(items) / sizeof(items[0]);
        REQUIRE(model.rowCount(block) == count + 1);
        for (int j = 0; j < count; j++) {
            CAPTURE(j);
            const UModelIndex item = model.index(j, 0, block);
            CHECK(str(itemTypeToUString(model.type(item))) == "PFR block entry");
            CHECK(str(itemSubtypeToUString(model.type(item), model.subtype(item))) == "Definition");
            CHECK(str(model.name(item)) == items[j].name);
            CHECK(str(model.text(item)) == "");
            CHECK(model.offset(item) == offset);
            CHECK(model.fullSize(item) == items[j].size);
            CHECK(str(model.info(item)).find(items[j].start) != std::string::npos);
            CHECK((str(model.info(item)) + "\n").find(items[j].end) != std::string::npos);
            offset += items[j].size;
        }
        CHECK(model.type(model.index(count, 0, block)) == Types::Padding);
        CHECK(str(model.info(block)).find(cases[i].info) != std::string::npos);
        CHECK(hasMessage(parser, "Intel PFR") == (cases[i].message != NULL));
        CHECK((cases[i].message == NULL || hasMessage(parser, cases[i].message)));
        const std::vector<COVERAGE_RECORD> coverage = coverageOf(model, block);
        REQUIRE(coverage.size() == (cases[i].verdicts[0] != 0 ? 2 : 0));
        for (size_t j = 0; j < coverage.size(); j++) {
            CHECK(coverage[j].check == CoverageChecks::PfrRanges);
            CHECK(coverage[j].offset == 0x1000 * (j + 1));
            CHECK(coverage[j].size == 0x1000);
            CHECK(coverage[j].verdict == cases[i].verdicts[j]);
        }
        const std::string security = str(parser.getSecurityInfo());
        CHECK(security.find("Intel PFR block found at base 3000h\nContent: Platform firmware manifest\n")
              != std::string::npos);
        CHECK(security.find("Flash range: 00003000h-00004000h Protection: 03h\n") != std::string::npos);
        CHECK((security.find("ECDSA P-256 signing key 2h:\n11A40665") != std::string::npos) == (i != 5));
    }
}

TEST_CASE("The keys that Intel's firmware resilience blocks share are in the security text once")
{
    std::vector<std::vector<UINT16>> regions;
    regions.push_back(region(0, 0, 0));
    regions.push_back(region(2, 1, 1));
    regions.push_back(region(1, 2, 4));
    std::string valid = intelDescriptor(regions)
        + std::string(0x1000, '\x5A')
        + ffsVolume(std::vector<std::string>(), 0x1000)
        + std::string(0x2000, '\xFF');
    const std::string block = signedPfrBlock(valid);
    valid.replace(0x3000, block.size(), block);
    valid.replace(0x4000, block.size(), block);
    for (int i = 0; i < 2; i++) {
        CAPTURE(i);
        // The second block has another root key, and the signing key is still the same
        std::string bytes = valid;
        if (i == 1)
            bytes[0x40A0] ^= 1;
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(bytes)) == U_SUCCESS);
        REQUIRE(countItems(model, Types::PfrBlock) == 2);
        const std::string security = str(parser.getSecurityInfo());
        const size_t first = security.find("Intel PFR block found at base 3000h\n");
        const size_t second = security.find("Intel PFR block found at base 4000h\n");
        REQUIRE(first != std::string::npos);
        REQUIRE(second != std::string::npos);
        const std::string firstText = security.substr(first, second - first);
        const std::string secondText = security.substr(second);
        CHECK(firstText.find("ECDSA P-256 root key:\n11A40665") != std::string::npos);
        CHECK(firstText.find("ECDSA P-256 signing key 2h:\n11A40665") != std::string::npos);
        CHECK(firstText.find("Signing key signature:\n4E4C528B") != std::string::npos);
        CHECK(secondText.find(i == 0 ? "ECDSA P-256 root key: same as in the block at base 3000h\n"
                                     : "ECDSA P-256 root key:\n10A40665")
              != std::string::npos);
        CHECK(secondText.find("ECDSA P-256 signing key 2h: same as in the block at base 3000h\n"
                              "Signing key signature: same as in the block at base 3000h\n")
              != std::string::npos);
        CHECK(secondText.find(i == 0 ? "Signing key signature: valid\nStored header signature:\n877E095C"
                                     : "Signing key signature: invalid\nStored header signature:\n877E095C")
              != std::string::npos);
    }
}

TEST_CASE("ITE controller firmware without a size ends at a blank bank, the next firmware or the next volume")
{
    const std::string plain = iteFirmware("ITE EC-V14.4", 0x10100);
    const std::string other = iteFirmwareWithJumpTable("ITE8380-EC-V1.43", 0x9000);
    SUBCASE("At the first bank of 32 KB that is blank, counted from its start")
    {
        const char blanks[] = { '\xFF', '\0' };
        for (size_t i = 0; i < sizeof(blanks); i++) {
            CAPTURE(i);
            const std::string rest(0x18000 - plain.size() + 0x8000, blanks[i]);
            const UByteArray image =
                imageWithControllerFirmware(std::string(0x1000, '\xFF') + plain + rest + "data");
            TreeModel model;
            FfsParser parser(&model);
            REQUIRE(parser.parse(image) == U_SUCCESS);
            REQUIRE(countItems(model, Types::ControllerFirmware) == 1);
            const UModelIndex item = firstItem(model, Types::ControllerFirmware);
            CHECK(model.subtype(item) == Subtypes::EmbeddedControllerFirmware);
            CHECK(model.name(item) == UString("ITE controller firmware"));
            CHECK(model.text(item) == UString("ITE EC-V14.4"));
            CHECK(str(model.info(item)).find("Firmware name: ITE EC-V14.4\nSize: not stated in the firmware")
                  != std::string::npos);
            CHECK(model.base(item) == 0x1000);
            CHECK(model.headerSize(item) == 0);
            CHECK(model.bodySize(item) == 0x18000);
            CHECK(ParserInvariants(&model).verify(image).empty());
        }
    }
    SUBCASE("At the next firmware and at the volume")
    {
        std::string first = plain + std::string(0xF00, '\x5E');
        // Some firmware has its marker twice
        first.replace(0x50, 0x10, first.substr(0x40, 0x10));
        const UByteArray image = imageWithControllerFirmware(first + other);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        REQUIRE(countItems(model, Types::ControllerFirmware) == 2);
        const UModelIndex item = firstItem(model, Types::ControllerFirmware);
        CHECK(model.bodySize(item) == first.size());
        CHECK(model.text(item).isEmpty());
        const UModelIndex next = model.index(item.row() + 1, 0, item.parent());
        CHECK(model.type(next) == Types::ControllerFirmware);
        CHECK(model.text(next) == UString("ITE8380-EC-V1.43"));
        CHECK(model.base(next) == first.size());
        CHECK(model.bodySize(next) == 0x9000);
        CHECK(model.type(model.index(next.row() + 1, 0, next.parent())) == Types::Volume);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("The blank rest of ITE controller firmware in front of a volume isn't part of it, however short it is")
{
    const std::string firmware = iteFirmware("ITE EC-V14.4", 0x10000);
    const UByteArray image = imageWithControllerFirmware(firmware + std::string(0x3000, '\xFF'));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex item = firstItem(model, Types::ControllerFirmware);
    REQUIRE(item.isValid());
    CHECK(model.bodySize(item) == firmware.size());
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("The header of newer ITE controller firmware gives its size, and the one of a loader its end")
{
    std::string loader = iteFirmware("ITELA1S-SB-V0.0720250312-NBD2", 0x2000);
    put(loader, 0x70, 0x5AA5C33C, 4);
    put(loader, 0x74, 0x21, 4);
    put(loader, 0x78, 0x2000, 4);
    put(loader, 0x7C, 0x3000, 4);
    put(loader, 0x80, 0x5000, 4);
    std::string code = iteFirmwareWithJumpTable("ITELA1S-EC-CODE V.001-20230423", 0x3000);
    put(code, 0xB0, 0x5AA5C33C, 4);
    put(code, 0xB4, 1, 4);
    put(code, 0xB8, 0, 4);
    put(code, 0xBC, 0x3000, 4);
    put(code, 0xC0, 0x400, 4);
    const UByteArray image = imageWithControllerFirmware(loader + code + std::string(0x400, '\x77'));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    REQUIRE(countItems(model, Types::ControllerFirmware) == 2);
    const UModelIndex first = firstItem(model, Types::ControllerFirmware);
    CHECK(model.subtype(first) == Subtypes::ControllerFirmwareLoader);
    CHECK(model.text(first) == UString("ITELA1S-SB-V0.0720250312-NBD2"));
    CHECK(model.bodySize(first) == 0x2000);
    CHECK(str(model.info(first))
              .find("Kind: Loader\nCode offset: 2000h\nCode size: 3000h (12288)\nSignature offset: 5000h")
          != std::string::npos);
    const UModelIndex second = model.index(first.row() + 1, 0, first.parent());
    CHECK(model.text(second) == UString("ITELA1S-EC-CODE V.001-20230423"));
    CHECK(model.bodySize(second) == 0x3000);
    CHECK(model.tailSize(second) == 0x400);
    CHECK(str(model.info(second))
              .find("Code size: 3000h (12288)\nSignature: not verified, the firmware doesn't hold the key")
          != std::string::npos);
    const std::string security = str(parser.getSecurityInfo());
    CHECK(security.find("ITE controller firmware found at base 2000h\n") != std::string::npos);
    CHECK(security.find("RSA signature:\n7777") != std::string::npos);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE(
    "ITE's marker without the start of firmware in front of it, or with a size that doesn't fit, stays padding")
{
    std::string cases[4];
    for (int i = 0; i < 4; i++)
        cases[i] = iteFirmware("ITE EC-V14.4", 0x2000);
    cases[0][0] = '\x55';
    cases[1][0x4C] = '\xAB';
    put(cases[2], 0x70, 0x5AA5C33C, 4); // A code size far larger than the data
    put(cases[2], 0x78, 0, 4);
    cases[3] = cases[3].substr(0x20); // The data starts behind the start of the firmware
    for (int i = 0; i < 4; i++) {
        CAPTURE(i);
        const UByteArray image = imageWithControllerFirmware(cases[i]);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(countItems(model, Types::ControllerFirmware) == 0);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

// ENE controller firmware: the code of an 8051 with a header at F80h, which holds the version of the boot code,
// its date and the chip family as text
static std::string eneFirmware(const std::string & family, const size_t size)
{
    std::string firmware(size, '\x5E');
    put(firmware, 0, 0x570F02, 3);
    firmware.replace(0xF80, 0x1D, std::string(0x1D, '\0'));
    put(firmware, 0xF80, 0x0000FFFF, 4);
    firmware.replace(0xF84, 5, bytesOfHex("0920200706"));
    firmware.replace(0xF89, family.size(), family);
    return firmware;
}

TEST_CASE("ENE controller firmware is an item whose size follows from the chip family")
{
    struct Case {
        const char* family;
        UINT32 size;
    };
    const Case cases[] = { { "904x", 0x28000 }, { "905x", 0x20000 }, { "954x", 0x28000 },
                           { "9800", 0x28000 }, { "", 0x20000 },     { "Haru", 0x20000 } };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const bool haru = std::string(cases[i].family) == "Haru";
        std::string firmware = eneFirmware(haru ? "" : cases[i].family, cases[i].size);
        if (haru) {
            firmware.replace(0, 4, bytesOfHex("800E1300"));
            firmware.replace(4, 4, bytesOfHex("20131223"));
            firmware.replace(8, 8, "ENE Haru");
        }
        // No signature where it would be
        if (cases[i].size == 0x28000)
            firmware.replace(0x27C00, 0x400, std::string(0x400, '\0'));
        const UByteArray image = imageWithControllerFirmware(std::string(0x1000, '\x11') + firmware + "data");
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        REQUIRE(countItems(model, Types::ControllerFirmware) == 1);
        const UModelIndex item = firstItem(model, Types::ControllerFirmware);
        CHECK(model.subtype(item) == Subtypes::EmbeddedControllerFirmware);
        CHECK(model.name(item) == UString("ENE controller firmware"));
        CHECK(model.text(item) == UString(haru ? "ENE Haru" : cases[i].family));
        CHECK(model.base(item) == 0x1000);
        CHECK(model.bodySize(item) == cases[i].size);
        const std::string info = str(model.info(item));
        CHECK(info.find("Boot code version: 09\nBoot code date: 06.07.2020") != std::string::npos);
        CHECK((info.find("Firmware name: ENE Haru\nFirmware date: 23.12.2013") != std::string::npos) == haru);
        CHECK((info.find("Chip family: ") != std::string::npos)
              == (model.text(item) == UString(cases[i].family) && *cases[i].family != '\0'));
        CHECK(info.find("Signature") == std::string::npos);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("What only looks like ENE controller firmware stays padding")
{
    std::string cases[5];
    for (int i = 0; i < 5; i++)
        cases[i] = eneFirmware("954x", 0x28000);
    cases[0][0] = '\x12';                   // Other code
    cases[1][0] = '\x80';                   // The other start without the name behind it
    put(cases[2], 0xF87, 0x13, 1);          // No month
    cases[3].replace(0xF89, 4, "955x");     // No known family
    cases[4] = cases[4].substr(0, 0x27000); // Larger than the data
    for (int i = 0; i < 5; i++) {
        CAPTURE(i);
        const UByteArray image = i == 4 ? toBytes(ffsVolume(std::vector<std::string>(), 0x1000) + cases[i])
                                        : imageWithControllerFirmware(cases[i]);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(countItems(model, Types::ControllerFirmware) == 0);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

// The PKCS#1 v1.5 signature with SHA-256 of the first 27C00h bytes of eneFirmware("954x", 0x28000), made with the
// published test key of manifestKeyModulus. Big-endian
static const char eneControllerSignature[] =
    "A69BF42047F4428AC6C8D855E634D950A931AF9C0665A3EDFA174602D15819DC8642B7A56E6299EDF953BD6D613783CB"
    "F30ABB60A95545E436ADA9EED8C397C6BBB962974FB50E8D44220CDA4B99D1C30856B08E9AFE94FDCAEB24E159625272"
    "A9ED9228D2BBFD191631A31EC6E1CDADF659AE5E70ACE7C2F3BC64D838C5A818B0AF6866BC6216DAC6D16AAE754FA630"
    "9F0CC30CD42937EAA60D16AC9632408ACEA2DAD7123B026EE116650A5AAD21A7ECEEC4A324EF0F4DB40BE5679BA0AD24"
    "434BB0611FA2BB57DFF207817A9777ED1B5F24A9B5A5B24CDF8471D289A6A1028F6C94B7E7AAF43C18A5537D5B5E0321"
    "A0F26A36EFE9937095B79318E9596E75";

TEST_CASE("MSI's signature of ENE controller firmware is checked with the key in a file of the same image")
{
    std::string firmware = eneFirmware("954x", 0x28000);
    firmware.replace(0x27F00, 0x100, bytesOfHex(eneControllerSignature));
    const std::string keyFile =
        ffsFileWithGuid(bytesOfHex("AD944D418D99D247BFCD4E882241DE32"), EFI_FV_FILETYPE_RAW,
                        std::string(0x5C, '\x33') + bytesOfHex(manifestKeyModulus) + "end");
    for (int i = 0; i < 3; i++) {
        CAPTURE(i);
        std::string block = firmware;
        if (i == 1)
            block[0x2000] = '\x5F';
        const std::vector<std::string> files(i == 2 ? 0 : 1, keyFile);
        const UByteArray image = toBytes(block + ffsVolume(files, 0x1000));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        REQUIRE(countItems(model, Types::ControllerFirmware) == 1);
        const UModelIndex item = firstItem(model, Types::ControllerFirmware);
        CHECK(model.bodySize(item) == 0x27F00);
        CHECK(model.tailSize(item) == 0x100);
        const char* const results[] = { "Signature: valid", "Signature: invalid",
                                        "Signature: not verified, the image doesn't hold the key" };
        CHECK(str(model.info(item)).find(results[i]) != std::string::npos);
        const std::string security = str(parser.getSecurityInfo());
        CHECK(security.find("ENE controller firmware found at base 0h\n") != std::string::npos);
        CHECK(security.find("RSA signature:\nA69BF42047F4428A") != std::string::npos);
        CHECK(security.find(results[i]) != std::string::npos);
        CHECK((security.find("RSA public key:\nB9D12BAED86EB560") != std::string::npos) == (i != 2));
        CHECK(hasMessage(parser, "ENE controller firmware signature is invalid") == (i == 1));
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

static UINT32 sumOfBytes(const std::string & data, const size_t offset, const size_t size)
{
    UINT32 sum = 0;
    for (size_t i = offset; i < offset + size; i++)
        sum += (UINT8)data[i];
    return sum;
}

// Keyboard controller firmware: a header with the size of the code in words and byte sums of the header and the
// code, and the code from 100h on
static std::string keyboardFirmware(const UINT32 id, const std::string & texts, const std::string & code)
{
    std::string firmware(0x100, '\0');
    put(firmware, 0, id, 4);
    put(firmware, 4, 0x4E, 4);
    put(firmware, 0x14, 0x20100, 4);
    put(firmware, 0x18, code.size() / 2, 4);
    put(firmware, 0x40, sumOfBytes(firmware, 0, 0x40), 4);
    put(firmware, 0x44, sumOfBytes(code, 0, code.size()), 4);
    firmware.replace(0x50, texts.size(), texts);
    return firmware + code;
}

// The second block of Insyde's firmware: its bytes from 8h on sum to zero up to the stated size, and some tables
// stand behind it
static std::string insydeKeyboardFirmware(const size_t size, const size_t tables)
{
    std::string firmware(size, '\x21');
    firmware.replace(0, 4, std::string("IN\0\0", 4));
    put(firmware, 8, 0, 2);
    put(firmware, 10, size, 4);
    put(firmware, 0x10, 1, 2);
    put(firmware, 0x14, 4, 2);
    firmware.replace(0x48, 21, "Insyde Software Corp.");
    firmware[size - 1] = '\0';
    firmware[size - 1] = (char)(0x100 - (UINT8)sumOfBytes(firmware, 8, size - 8));
    return firmware + std::string(tables, '\x42');
}

TEST_CASE("Keyboard controller firmware is an item with the size its header states")
{
    const std::string texts = std::string("$ML0W.02.ML$\0\0\0\0", 16) + "0W.02ML.01.05 ";
    const std::string code = std::string(0x1000, '\x35') + "Insyde Software Corp." + std::string(11, '\x35');
    for (int i = 0; i < 4; i++) {
        CAPTURE(i);
        const bool insyde = i % 2 == 0;
        const UINT32 ids[] = { 0x1678, 0x8761, 0xF1008761, 0x8761 };
        std::string firmware =
            keyboardFirmware(ids[i], insyde ? texts : "", insyde ? code : std::string(0x1000, '\x35'));
        if (i == 3)
            firmware[0x200] = '\x36';
        const UByteArray image = imageWithControllerFirmware(std::string(0x40, '\x11') + firmware + "data");
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        REQUIRE(countItems(model, Types::ControllerFirmware) == 1);
        const UModelIndex item = firstItem(model, Types::ControllerFirmware);
        CHECK(model.subtype(item) == Subtypes::KeyboardControllerFirmware);
        CHECK(model.name(item) == UString("Keyboard controller firmware"));
        CHECK(model.text(item) == UString(insyde ? "0W.02ML.01.05" : ""));
        CHECK(model.base(item) == 0x40);
        CHECK(model.headerSize(item) == 0x100);
        CHECK(model.bodySize(item) == firmware.size() - 0x100);
        const std::string info = str(model.info(item));
        CHECK((info.find("Vendor: Insyde\nProject: ML0W.02.ML\nVersion: 0W.02ML.01.05\n") != std::string::npos)
              == insyde);
        CHECK(info.find(str(usprintf("Header ID: %Xh\nFlags: 4Eh\n", ids[i]))) != std::string::npos);
        CHECK(info.find(i == 3 ? ", invalid, should be 35001h" : ", valid") != std::string::npos);
        CHECK(hasMessage(parser, "Keyboard controller firmware code checksum is invalid") == (i == 3));
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("The second block of Insyde's keyboard controller firmware is an item with the tables behind it")
{
    const std::string first = keyboardFirmware(0x1678, "", std::string(0x1000, '\x35'));
    for (int i = 0; i < 4; i++) {
        CAPTURE(i);
        // Without blank bytes behind them, nothing tells where the tables end
        std::string second = insydeKeyboardFirmware(0x1234, i == 1 ? 0 : 0x321);
        if (i == 2)
            second[0x1000] = '\x22';
        const std::string rest = i == 3 ? std::string(0x3000, '\x42') : std::string(0x1000, '\xFF');
        const UByteArray image = imageWithControllerFirmware(first + second + rest);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        REQUIRE(countItems(model, Types::ControllerFirmware) == 2);
        const UModelIndex before = firstItem(model, Types::ControllerFirmware);
        const UModelIndex item = model.index(before.row() + 1, 0, before.parent());
        CHECK(model.subtype(item) == Subtypes::KeyboardControllerFirmware);
        CHECK(model.name(item) == UString("Keyboard controller firmware"));
        CHECK(model.text(item).isEmpty());
        CHECK(str(model.info(item)).find("Vendor: Insyde\n") != std::string::npos);
        CHECK(model.base(item) == first.size());
        CHECK(model.bodySize(item) == (i == 3 ? 0x1234 : second.size()));
        CHECK(str(model.info(item))
                  .find(std::string("Vendor: Insyde\nChecked size: 1234h (4660)\nChecksum: ")
                        + (i == 2 ? "invalid" : "valid"))
              != std::string::npos);
        CHECK(hasMessage(parser, "Keyboard controller firmware checksum is invalid") == (i == 2));
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("The ID of keyboard controller firmware alone makes no item")
{
    std::string cases[5];
    for (int i = 0; i < 5; i++)
        cases[i] = keyboardFirmware(0x1678, "", std::string(0x1000, '\x35'));
    cases[0][0x41] = '\x7F';              // The header's sum is wrong
    cases[1] = cases[1].substr(0, 0x900); // The code doesn't fit
    cases[2] = keyboardFirmware(0x8761, "", "");
    cases[3] = insydeKeyboardFirmware(0x1234, 0);
    cases[3][0x10] = '\x02'; // Another field than in the real ones
    cases[4] = insydeKeyboardFirmware(0x1234, 0).substr(0, 0x900);
    for (int i = 0; i < 5; i++) {
        CAPTURE(i);
        const UByteArray image = toBytes(ffsVolume(std::vector<std::string>(), 0x1000) + cases[i]);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(countItems(model, Types::ControllerFirmware) == 0);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

// The public key of a pair made for these tests, and its signatures of the header and the code of the two kinds of
// signed firmware below. All numbers are big-endian
static const char microchipTestKey[] =
    "B96EE28CC55B50FE20C250EA6CDB66B4ADE7A54A1DBFFF34CF241F910394EDFF319C9E49E3C8E5B32D0C11E1D56DC183"
    "CD23B75FBEBFB32E9AEF721099490EF9905E9F80C98FD78D31935113735D407A673100C9719D2EEFD4857AD259976C4C";
static const char microchipHeaderSignature1[] =
    "B0D23238A12E3B3A1EFD905D5E6B5E5349DE3A711DB7A89C5F41EC4B10D2F41129082FE7238AF37C757EF620D8A235F5"
    "9AD30357536EFB79B952F77636491994EBEA28FF452E5541FA99E8514D44298D48DEA603E8A7AF5F127197AB68ED35DC";
static const char microchipCodeSignature1[] =
    "AD6ADC8D5356C5ECD1E37A787C8290837DAFC6A3D4655565B643605E26DEEA40DBBEA622E4C75AF474FA20428A97D9D6"
    "CE190F1A6E098A27F81413BB3E7C1C110776BD26696EC4FE9AD6198CCCA415A1D76E5F4909BD5BD5951F579BF240F7FA";
static const char microchipHeaderSignature2[] =
    "E8DF41F31011E32DD1338FBF2FC0083840270E277F3007FE1ED58C849C305A7D0588B6AF34DACF030538C63C08A63B77"
    "C365F74D2ACA5C755AAAEAE397E31E6557A66DA1A561E7598E8A65B7B99DA56CFE40E7098FDDACC3D11D88A6F104495C";
static const char microchipCodeSignature2[] =
    "6552AD78E6C198B5B60723BAB3F40A35CCC1BEC2EC356396B197DDF730CA02E2A062B1F1B928B2887A7D08D9EEDD809E"
    "ACB7850CCED1F13D3A00BB578ABF311329165569AAE856E535797A2409BCFD9436BF1B1851F3D77423F3FEA3092D018A";

struct MicrochipCase {
    UINT8 version;
    UINT32 payloadOffset;
    UINT8 flags; // The second byte of three, 80h for encrypted code
    bool isSigned;
    UINT32 codeHashOffset; // From the end of the code
    UINT32 tailSize;
    const char* checks;
};

static const char microchipHashes[] = "Header hash: valid\nCode hash: valid";
static const char microchipNoKey[] = "Signature: not verified, the firmware doesn't hold the key";
static const char microchipSigned[] =
    "Header hash: valid\nCode hash: valid\nHeader signature: valid\nCode signature: valid";
static const MicrochipCase microchipCases[] = {
    { 0, 0x40, 0x00, false, 0, 4, "Code checksum: " },
    { 0, 0x40, 0x80, false, 0, 4, NULL },
    { 0, 0x80, 0x00, false, 0, 0x20, microchipHashes },
    { 0, 0x80, 0x80, false, 0x40, 0x60, microchipHashes },
    { 0, 0x80, 0x80, true, 0x40, 0x80, microchipNoKey },
    { 1, 0xC0, 0x80, false, 0x40, 0x60, microchipHashes },
    { 1, 0xC0, 0x40, false, 0x40, 0x60, "Hashes: not verified, how they are made isn't known" },
    { 2, 0x140, 0x00, false, 0xE0, 0x110, microchipHashes },
    { 3, 0x140, 0x00, true, 0xE0, 0x170, microchipSigned },
    { 3, 0x180, 0x80, true, 0x160, 0x1F0, microchipSigned },
    { 3, 0x180, 0x80, false, 0x160, 0x1F0, microchipHashes },
};

static std::string sha2(const std::string & data, const bool large)
{
    UINT8 hash[SHA384_HASH_SIZE] = { 0 };
    if (large)
        sha384(data.data(), (unsigned long)data.size(), hash);
    else
        sha256(data.data(), (unsigned long)data.size(), hash);
    return std::string(reinterpret_cast<const char*>(hash), large ? SHA384_HASH_SIZE : SHA256_HASH_SIZE);
}

// Microchip controller firmware: the fields of SMSC's, whose name the chips had before, and by version and payload
// offset different hashes and signatures around the code
static std::string microchipFirmware(const MicrochipCase & item)
{
    const bool large = item.version > 1;
    const std::string code = "EC FW " + std::string(0x100 - 6, '\x3C');
    std::string header(item.payloadOffset, '\0');
    header.replace(0, 4, "PHCM");
    header[4] = (char)item.version;
    header[6] = (char)item.flags;
    put(header, 8, 0x000C0000, 4);
    put(header, 0xC, 0x000C0181, 4);
    put(header, 0x10, code.size() / (large ? 128 : 64), 2);
    put(header, 0x14, item.payloadOffset, 4);
    std::string tail(item.tailSize, '\x77');
    if (large && item.isSigned)
        header.replace(0x50, 0x60, bytesOfHex(microchipTestKey));
    if (item.payloadOffset == 0x40) {
        put(tail, 0, crc32(0, reinterpret_cast<const UINT8*>(code.data()), (uInt)code.size()), 4);
        return header + code + tail;
    }
    const size_t headerHash = large ? 0xB0 : 0x40;
    if (!large && item.isSigned)
        header.replace(0x40, 0x40, std::string(0x40, '\x55'));
    else if (item.flags != 0x40)
        header.replace(headerHash, large ? 48 : 32, sha2(header.substr(0, headerHash), large));
    if (large || !item.isSigned)
        tail.replace(item.codeHashOffset, large ? 48 : 32,
                     sha2(code + tail.substr(0, item.codeHashOffset), large));
    if (large && item.isSigned) {
        const bool first = item.payloadOffset == 0x140;
        header.replace(0xE0, 0x60, bytesOfHex(first ? microchipHeaderSignature1 : microchipHeaderSignature2));
        tail.replace(item.codeHashOffset + 48, 0x60,
                     bytesOfHex(first ? microchipCodeSignature1 : microchipCodeSignature2));
    }
    return header + code + tail;
}

TEST_CASE("Microchip controller firmware is an item whose hashes are checked")
{
    for (size_t i = 0; i < sizeof(microchipCases) / sizeof(microchipCases[0]); i++) {
        CAPTURE(i);
        const MicrochipCase & expected = microchipCases[i];
        const std::string firmware = microchipFirmware(expected);
        const UByteArray image = imageWithControllerFirmware(std::string(0x40, '\x11') + firmware + "data");
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        REQUIRE(countItems(model, Types::ControllerFirmware) == 1);
        const UModelIndex item = firstItem(model, Types::ControllerFirmware);
        const bool encrypted = (expected.flags & 0x80) != 0;
        CHECK(model.subtype(item) == Subtypes::EmbeddedControllerFirmware);
        CHECK(model.name(item) == UString("Microchip controller firmware"));
        CHECK(model.text(item).isEmpty());
        CHECK(str(model.info(item))
                  .find(encrypted ? "Encrypted: yes\n" : "Encrypted: no\nKind: Embedded controller\n")
              != std::string::npos);
        CHECK(model.base(item) == 0x40);
        CHECK(model.headerSize(item) == expected.payloadOffset);
        CHECK(model.bodySize(item) == 0x100);
        CHECK(model.tailSize(item) == expected.tailSize);
        const std::string info = str(model.info(item));
        CHECK(info.find(str(usprintf("Header version: %u\nFlags: 00%02X00h\nEncrypted: %s\n", expected.version,
                                     expected.flags, encrypted ? "yes" : "no")))
              != std::string::npos);
        CHECK(info.find("Load address: 000C0000h\nEntry point: 000C0181h\nCode size: 100h (256)\n")
              != std::string::npos);
        if (expected.checks)
            CHECK(info.find(expected.checks) != std::string::npos);
        CHECK(info.find("invalid") == std::string::npos);
        const std::string security = str(parser.getSecurityInfo());
        CHECK((security.find("Microchip controller firmware found at base 40h\n") != std::string::npos)
              == (expected.payloadOffset != 0x40 && expected.flags != 0x40));
        CHECK((security.find("ECDSA public key:\nB96EE28CC55B50FE") != std::string::npos)
              == (expected.version == 3 && expected.isSigned));
        CHECK_FALSE(hasMessage(parser, "invalid"));
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("A changed byte of Microchip controller firmware makes its hash or checksum invalid")
{
    const size_t indexes[] = { 0, 2, 3, 7, 8, 2, 7 };
    for (size_t i = 0; i < sizeof(indexes) / sizeof(indexes[0]); i++) {
        CAPTURE(i);
        const MicrochipCase & changed = microchipCases[indexes[i]];
        const bool inHeader = i > 4;
        std::string firmware = microchipFirmware(changed);
        firmware[inHeader ? 0x0B : changed.payloadOffset + 0x80] ^= 1;
        const UByteArray image = imageWithControllerFirmware(firmware);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex item = firstItem(model, Types::ControllerFirmware);
        REQUIRE(item.isValid());
        const std::string info = str(model.info(item));
        CHECK(info.find(i == 0         ? ", invalid, should be "
                            : inHeader ? "Header hash: invalid"
                                       : "Code hash: invalid")
              != std::string::npos);
        CHECK(hasMessage(parser,
                         i == 0         ? "Microchip controller firmware code checksum is invalid"
                             : inHeader ? "Microchip controller firmware header hash is invalid"
                                        : "Microchip controller firmware code hash is invalid"));
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("The signatures of Microchip controller firmware are verified with the key in its header")
{
    const size_t codeSignature = 0x180 + 0x100 + 0x160 + 48;
    const struct {
        size_t changed;
        const char* info;
        bool header; // Whether the signature of the header is invalid
        bool code;
    } cases[] = {
        { 0x0B, "Header hash: invalid\nCode hash: valid\nHeader signature: invalid\nCode signature: valid", true,
          false },
        { 0xE8, "Header hash: valid\nCode hash: valid\nHeader signature: invalid\nCode signature: valid", true,
          false },
        { 0x200, "Header hash: valid\nCode hash: invalid\nHeader signature: valid\nCode signature: invalid", false,
          true },
        { codeSignature, "Header hash: valid\nCode hash: valid\nHeader signature: valid\nCode signature: invalid",
          false, true },
        // A key that is no point of the curve
        { 0x58, "Header hash: invalid\nCode hash: valid\nHeader signature: invalid\nCode signature: invalid", true,
          true },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string firmware = microchipFirmware(microchipCases[9]);
        firmware[cases[i].changed] ^= 1;
        const UByteArray image = imageWithControllerFirmware(firmware);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex item = firstItem(model, Types::ControllerFirmware);
        REQUIRE(item.isValid());
        CHECK(str(model.info(item)).find(cases[i].info) != std::string::npos);
        CHECK(hasMessage(parser, "Microchip controller firmware header signature is invalid") == cases[i].header);
        CHECK(hasMessage(parser, "Microchip controller firmware code signature is invalid") == cases[i].code);
    }
}

TEST_CASE("The start of Microchip controller firmware stays padding when the rest is unknown or doesn't fit")
{
    std::string cases[4];
    for (int i = 0; i < 4; i++)
        cases[i] = microchipFirmware(microchipCases[7]);
    cases[0][4] = '\x04';                 // Unknown version
    put(cases[1], 0x14, 0x100, 4);        // Unknown place of the code
    put(cases[2], 0x10, 0, 2);            // No code
    cases[3] = cases[3].substr(0, 0x240); // Without the end
    for (int i = 0; i < 4; i++) {
        CAPTURE(i);
        const UByteArray image = toBytes(ffsVolume(std::vector<std::string>(), 0x1000) + cases[i]);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(countItems(model, Types::ControllerFirmware) == 0);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("The items in an AMI ROM hole file are shown")
{
    const std::string firmware = microchipFirmware(microchipCases[2]);
    const std::string hole = ffsVolume(std::vector<std::string>(), 0x1000) + std::string(0x20, '\xFF') + firmware;
    const std::vector<std::string> files(
        1, ffsFileWithGuid(std::string(AMI_ROM_HOLE_FILE_GUID_11.constData(), 16), EFI_FV_FILETYPE_RAW, hole));
    const UByteArray image = toBytes(ffsVolume(files, 0x4000));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex file = firstItem(model, Types::File);
    REQUIRE(file.isValid());
    CHECK(model.text(file) == UString("AMI ROM hole"));
    REQUIRE(model.rowCount(file) == 3);
    const UModelIndex volume = model.index(0, 0, file);
    CHECK(model.type(volume) == Types::Volume);
    CHECK(model.type(model.index(1, 0, file)) == Types::Padding);
    CHECK(model.subtype(model.index(2, 0, file)) == Subtypes::EmbeddedControllerFirmware);
    const std::vector<PIN_RECORD> pins = pinsOf(model, file);
    REQUIRE(pins.size() == 1);
    CHECK(pins[0].reason == PinReasons::RomHole);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

// Cypress USB-C controller firmware: the silicon ID, then rows of flash data, each with its number, its size and a
// checksum, and between line breaks
static std::string cypressFirmware(const size_t rows, const bool colon)
{
    std::string firmware = bytesOfHex("300011C00000");
    for (size_t i = 0; i < rows; i++) {
        std::string row(5, '\0');
        row[1] = (char)(i >> 8);
        row[2] = (char)(0x76 + i);
        row[4] = '\x80';
        row += std::string(0x80, (char)(i * 3));
        firmware += "\r\n:" + row + (char)(0x100 - (UINT8)sumOfBytes(row, 0, row.size()));
    }
    return firmware + (colon ? "\r\n:" : "\r\n");
}

TEST_CASE("Cypress USB-C controller firmware ends behind its last valid row")
{
    for (int i = 0; i < 4; i++) {
        CAPTURE(i);
        const size_t rows = i == 3 ? 1 : 5;
        const std::string firmware = cypressFirmware(rows, i == 1);
        std::string changed = firmware;
        if (i == 2)
            changed[6 + 2 * 0x89 + 0x20] ^= 1; // In the third row
        const UByteArray image = imageWithControllerFirmware(std::string(0x40, '\x11') + changed);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        REQUIRE(countItems(model, Types::ControllerFirmware) == (i == 3 ? 0 : 1));
        CHECK(ParserInvariants(&model).verify(image).empty());
        if (i == 3)
            continue;
        const UModelIndex item = firstItem(model, Types::ControllerFirmware);
        CHECK(model.subtype(item) == Subtypes::UsbcControllerFirmware);
        CHECK(model.name(item) == UString("Cypress USB-C controller firmware"));
        CHECK(model.base(item) == 0x40);
        CHECK(model.bodySize(item) == (i == 2 ? 6 + 2 * 0x89 + 2 : firmware.size()));
        CHECK(str(model.info(item))
                  .find(i == 2 ? "Silicon ID: 300011C0h\nNumber of rows: 2\nFirst row: 76h\nLast row: 77h\n"
                                 "Data size: 100h (256)"
                               : "Silicon ID: 300011C0h\nNumber of rows: 5\nFirst row: 76h\nLast row: 7Ah\n"
                                 "Data size: 280h (640)")
              != std::string::npos);
    }
}

// The data of a block with the configuration of Texas Instruments' USB-C controllers: a hash and what it covers
static std::string tiConfiguration(const UINT16 vendorId, const UINT16 productId)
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

static std::string tiBlockHeader(const UINT16 number, const UINT16 size)
{
    std::string header(8, '\0');
    put(header, 0, number, 2);
    put(header, 2, size, 2);
    put(header, 4, 100, 2);
    put(header, 6, 0x77, 2);
    return header;
}

TEST_CASE("TI USB-C controller firmware ends behind its code")
{
    const UINT32 codeSizes[] = { 0x300, 0x100001, 0x300, 0xFF }; // The third has another second signature
    for (int i = 0; i < 4; i++) {
        CAPTURE(i);
        std::string firmware(0x480 + 0x300, '\x5A');
        put(firmware, 0, 0xACE00001, 4);
        put(firmware, 4, i == 2 ? 0xFFFFFFFF : 0xFFFFFFFE, 4);
        put(firmware, 8, 0x480, 4);
        put(firmware, 12, codeSizes[i], 4);
        put(firmware, 0x34, 0xF7071005, 4);
        const UByteArray image =
            imageWithControllerFirmware(std::string(0x41, '\x11') + firmware + std::string(0x20, '\x22'));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        REQUIRE(countItems(model, Types::ControllerFirmware) == (i == 0 ? 1 : 0));
        if (i != 0)
            continue;
        const UModelIndex item = firstItem(model, Types::ControllerFirmware);
        CHECK(model.subtype(item) == Subtypes::UsbcControllerFirmware);
        CHECK(str(model.name(item)) == "TI USB-C controller firmware");
        CHECK(str(model.text(item)) == "F707.10.05");
        CHECK(model.base(item) == 0x41);
        CHECK(model.bodySize(item) == firmware.size());
        CHECK(str(model.info(item)).find("Version: F707.10.05\nCode offset: 480h\nCode size: 300h (768)")
              != std::string::npos);
    }
}

TEST_CASE("A configuration of TI USB-C controllers is an item, and its hashes are checked")
{
    for (int i = 0; i < 4; i++) {
        CAPTURE(i);
        std::string block =
            std::string("\x03\0\xEA\xAC", 4) + tiBlockHeader(12, 0x800) + tiConfiguration(0x17EF, 0xA5D7);
        std::string hash(SHA256_HASH_SIZE, '\0');
        sha256(block.data(), (unsigned long)block.size(), &hash[0]);
        block += hash;
        if (i == 1)
            block[0x200] ^= 1; // Covered by both hashes
        else if (i == 2)
            block[0x820] ^= 1; // In the second hash
        else if (i == 3)
            block[0x30] ^= 1; // The signature of the configuration itself
        const UByteArray image =
            imageWithControllerFirmware(std::string(0x41, '\x11') + block + std::string(0x20, '\x22'));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        REQUIRE(countItems(model, Types::ControllerFirmware) == (i == 3 ? 0 : 1));
        if (i == 3)
            continue;
        const UModelIndex item = firstItem(model, Types::ControllerFirmware);
        CHECK(str(model.name(item)) == "TI USB-C controller configuration");
        CHECK(model.bodySize(item) == 0x82C);
        const std::string info = str(model.info(item));
        CHECK(info.find("USB vendor ID: 17EFh (Lenovo)\nUSB product ID: A5D7h\n") != std::string::npos);
        CHECK(info.find(i == 1       ? "Configuration hash: invalid\nBlock hash: invalid"
                            : i == 2 ? "Configuration hash: valid\nBlock hash: invalid"
                                     : "Configuration hash: valid\nBlock hash: valid")
              != std::string::npos);
        CHECK(hasMessage(parser, "TI USB-C controller configuration hash is invalid") == (i != 0));
    }
}

TEST_CASE("TI USB-C controller firmware in blocks is one item up to its configuration and a hash of it all")
{
    for (int i = 0; i < 4; i++) {
        CAPTURE(i);
        std::string data(0x7E0, '\x44');
        std::string hash(SHA256_HASH_SIZE, '\0');
        sha256(data.data(), (unsigned long)data.size(), &hash[0]);
        std::string firmware = std::string("\x03\0\xEF\xAC", 4) + tiBlockHeader(2, 0x800) + hash + data;
        firmware += tiBlockHeader(1, 0x400) + std::string(0x400, '\x55');
        firmware += tiBlockHeader(i == 3 ? 3 : 2, 0x300) + std::string(0x300, '\x66');
        firmware += tiBlockHeader(3, 0x800) + tiConfiguration(0x03F0, 0);
        sha256(firmware.data(), (unsigned long)firmware.size(), &hash[0]);
        if (i == 1)
            firmware += std::string(0x20, '\x22'); // Not a hash
        else
            firmware += hash;
        if (i == 2)
            firmware[0x100] ^= 1; // In the header, which makes the hash at the end something else as well
        const UByteArray image =
            imageWithControllerFirmware(std::string(0x41, '\x11') + firmware + std::string(0x20, '\x22'));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        if (i == 3) {
            CHECK(countItems(model, Types::ControllerFirmware) == 0);
            continue;
        }
        const UModelIndex item = firstItem(model, Types::ControllerFirmware);
        REQUIRE(item.isValid());
        CHECK(str(model.name(item)) == "TI USB-C controller firmware");
        CHECK(model.bodySize(item) == firmware.size() - (i == 0 ? 0 : SHA256_HASH_SIZE));
        const std::string info = str(model.info(item));
        CHECK(info.find(std::string("Number of data blocks: 2\nHeader hash: ")
                        + (i == 2 ? "invalid" : "valid")
                        + "\nUSB vendor ID: 03F0h (HP)\nUSB product ID: 0000h\nConfiguration hash: valid\n")
              != std::string::npos);
        CHECK((info.find("Firmware hash: valid\n") != std::string::npos) == (i == 0));
        CHECK(hasMessage(parser, "TI USB-C controller firmware header hash is invalid") == (i == 2));
        CHECK(model.rowCount(item) == 0);
    }
}

TEST_CASE("Known controller firmware at the start of a part of HP controller firmware is an item in it")
{
    std::string block = std::string("\x03\0\xEA\xAC", 4) + tiBlockHeader(12, 0x800) + tiConfiguration(0x03F0, 0);
    std::string hash(SHA256_HASH_SIZE, '\0');
    sha256(block.data(), (unsigned long)block.size(), &hash[0]);
    block += hash;
    for (int i = 0; i < 3; i++) {
        CAPTURE(i);
        const std::string data = (i == 2 ? std::string(4, '\x11') : std::string())
            + block
            + block
            + (i == 1 ? std::string(5, '\x22') : std::string());
        std::string parts(20, '\0');
        put(parts, 0, 0x4C4F4144, 4);
        put(parts, 4, 1, 4);
        put(parts, 8, 0x54445054, 4); // "TDPT"
        put(parts, 12, parts.size(), 4);
        put(parts, 16, data.size(), 4);
        const UByteArray image = toBytes(ffsVolume(std::vector<std::string>(), 0x1000) + parts + data);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const UModelIndex list = firstItem(model, Types::ControllerFirmware);
        REQUIRE(list.isValid());
        REQUIRE(model.subtype(list) == Subtypes::ControllerFirmwareParts);
        const UModelIndex part = model.index(0, 0, list);
        CHECK(str(model.name(part)) == "TDPT");
        REQUIRE(model.rowCount(part) == (i == 0 ? 2 : i == 1 ? 3 : 0));
        if (i == 2)
            continue;
        CHECK(str(model.name(model.index(1, 0, part))) == "TI USB-C controller configuration");
        CHECK(model.offset(model.index(1, 0, part)) == 12 + block.size());
        if (i == 1)
            CHECK(model.type(model.index(2, 0, part)) == Types::Padding);
    }
}

TEST_CASE("AMD IMC firmware is found by the marker in it")
{
    for (int i = 0; i < 4; i++) {
        CAPTURE(i);
        std::string firmware(0x10000, '\x5A');
        const std::string marker = std::string("_AMD_IMC_C\0\0KABINI 2013-02-01  Revision: 1.0.3 \0", 48);
        firmware.replace(0x2000, marker.size(), marker);
        firmware[0x200A] = (char)(0x100 - (UINT8)sumOfBytes(firmware, 0, firmware.size()));
        if (i == 1)
            firmware[0x9000] ^= 1;
        else if (i == 2)
            firmware[0x2007] = 'X'; // In the marker
        else if (i == 3)
            firmware.erase(0, 0x10); // The marker stands too close to the start of the area
        const UByteArray image = i == 3
            ? imageWithControllerFirmware(firmware)
            : imageWithControllerFirmware(std::string(0x41, '\x11') + firmware + std::string(0x20, '\x22'));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        REQUIRE(countItems(model, Types::ControllerFirmware) == (i < 2 ? 1 : 0));
        CHECK(hasMessage(parser, "AMD IMC firmware checksum is invalid") == (i == 1));
        if (i >= 2)
            continue;
        const UModelIndex item = firstItem(model, Types::ControllerFirmware);
        CHECK(model.subtype(item) == Subtypes::EmbeddedControllerFirmware);
        CHECK(str(model.name(item)) == "AMD IMC firmware");
        CHECK(str(model.text(item)) == "KABINI 1.0.3");
        CHECK(model.base(item) == 0x41);
        CHECK(model.bodySize(item) == 0x10000);
        CHECK(str(model.info(item))
                  .find(std::string("Chip: KABINI\nDate: 2013-02-01\nRevision: 1.0.3\nChecksum: ")
                        + (i == 0 ? "valid" : "invalid"))
              != std::string::npos);
    }
}

// Firmware of AMD's desktop chipsets. In the larger form 40h bytes behind the code are not in the checksum
static std::string promontoryFirmware(const bool large)
{
    const size_t codeSize = large ? 0x20000 : 0x1C000;
    std::string firmware(12 + codeSize + (large ? 0x40 : 0), '\x5A');
    firmware.replace(0, 4, "_PT_");
    put(firmware, 4, firmware.size(), 4);
    firmware.replace(0x8C, 3, "\x21\x04\x28");
    firmware.replace(0x93, 8, large ? "3328A_FW" : "3306B_FW");
    put(firmware, 8, sumOfBytes(firmware, 12, codeSize), 4);
    return firmware;
}

TEST_CASE("AMD Promontory firmware is checked by its size, chip and checksum")
{
    for (int i = 0; i < 5; i++) {
        CAPTURE(i);
        std::string firmware = promontoryFirmware(i == 1);
        if (i == 2)
            firmware[0x9000] ^= 1;
        else if (i == 3)
            firmware[0x93] = '\0'; // In the name of the chip
        else if (i == 4)
            firmware[4] ^= 1; // In the size
        const UByteArray image =
            imageWithControllerFirmware(std::string(0x41, '\x11') + firmware + std::string(0x20, '\x22'));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        REQUIRE(countItems(model, Types::ControllerFirmware) == (i < 3 ? 1 : 0));
        CHECK(hasMessage(parser, "AMD Promontory firmware checksum is invalid") == (i == 2));
        if (i >= 3)
            continue;
        const UModelIndex item = firstItem(model, Types::ControllerFirmware);
        CHECK(model.subtype(item) == Subtypes::ChipsetControllerFirmware);
        CHECK(str(model.name(item)) == "AMD Promontory firmware");
        CHECK(str(model.text(item)) == (i == 1 ? "3328A" : "3306B"));
        CHECK(model.bodySize(item) == firmware.size());
        const std::string info = str(model.info(item));
        CHECK(info.find(i == 1 ? "Chip: 3328A\nDate: 28.04.2021\nChecksum: "
                               : "Chip: 3306B\nDate: 28.04.2021\nChecksum: ")
              != std::string::npos);
        CHECK((info.find(i == 2 ? "h, invalid" : "h, valid") != std::string::npos));
    }
}

// AMD xHCI firmware whose second signature stands at the offset the first one is followed by
static std::string xhciFirmware(const UINT16 signatureOffset, const UINT16 codeSize)
{
    std::string firmware(0x10 + signatureOffset + codeSize, '\x5A');
    firmware.replace(0, 2, "\xAA\x55");
    put(firmware, 2, signatureOffset, 2);
    put(firmware, 8, codeSize, 2);
    firmware.replace(signatureOffset, 6, "\x69\x04\x6E\xC3\x6F\xC9");
    return firmware;
}

TEST_CASE("AMD xHCI firmware is one part, or 8000h bytes of another part and that one")
{
    std::string first(0x8000, '\x33');
    put(first, 0, 0x00F80780, 4);
    std::string other = first;
    other[0] = '\x81';
    std::string broken = xhciFirmware(0x0E, 0x300);
    broken[0x12] ^= 1; // In the second signature
    const struct {
        std::string data;
        size_t size; // 0 for no item
        const char* info;
    } cases[] = {
        { xhciFirmware(0x0E, 0x300), 0x31E, "Number of parts: 1\nCode size: 300h (768)" },
        { xhciFirmware(0x18, 0x400), 0x428, "Number of parts: 1\nCode size: 400h (1024)" },
        { first + xhciFirmware(0x18, 0x400), 0x8428, "Number of parts: 2\nCode size: 400h (1024)" },
        { first + xhciFirmware(0x0E, 0x300), 0x831E, "Number of parts: 2\nCode size: 300h (768)" },
        { other + xhciFirmware(0x0E, 0x300), 0x31E, "Number of parts: 1\nCode size: 300h (768)" },
        { broken, 0, "" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image =
            imageWithControllerFirmware(std::string(0x41, '\x11') + cases[i].data + std::string(0x20, '\x22'));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        REQUIRE(countItems(model, Types::ControllerFirmware) == (cases[i].size != 0 ? 1 : 0));
        if (cases[i].size == 0)
            continue;
        const UModelIndex item = firstItem(model, Types::ControllerFirmware);
        CHECK(model.subtype(item) == Subtypes::UsbControllerFirmware);
        CHECK(str(model.name(item)) == "AMD xHCI firmware");
        CHECK(model.bodySize(item) == cases[i].size);
        CHECK(model.base(item) == 0x41 + cases[i].data.size() - cases[i].size);
        CHECK(str(model.info(item)).find(cases[i].info) != std::string::npos);
    }
}

// An image with a piece of controller firmware between other data, and its item when there is one
static UModelIndex parseOneController(TreeModel & model, FfsParser & parser, const std::string & firmware)
{
    const UByteArray image =
        imageWithControllerFirmware(std::string(0x41, '\x11') + firmware + std::string(0x20, '\x22'));
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    return firstItem(model, Types::ControllerFirmware);
}

TEST_CASE("Parade retimer firmware is found by the texts behind its code")
{
    for (int i = 0; i < 3; i++) {
        CAPTURE(i);
        std::string firmware(0xE000, '\xFF');
        firmware.replace(0, 8, "\x78\xFF\xE4\xF6\xD8\xFD\x90\x08");
        firmware.replace(0x7000, 8,
                         std::string("\x55\xAA\x01\x1F"
                                     "AMD\0",
                                     8));
        firmware.replace(0x701F, 22, std::string("With Bootloader 1.0.1\0", 22));
        firmware.replace(0x703D, 44, std::string("PS8830 retimer only generic project 20211025\0", 44));
        firmware[0x703D + 44] = '\0';
        if (i == 1)
            firmware[0] = '\x79'; // Other code
        else if (i == 2)
            firmware[0x703D] = 'X'; // Another chip
        TreeModel model;
        FfsParser parser(&model);
        const UModelIndex item = parseOneController(model, parser, firmware);
        REQUIRE(item.isValid() == (i == 0));
        if (i != 0)
            continue;
        CHECK(model.subtype(item) == Subtypes::UsbcControllerFirmware);
        CHECK(str(model.name(item)) == "Parade USB4 retimer firmware");
        CHECK(str(model.text(item)) == "PS8830");
        CHECK(model.bodySize(item) == 0xE000);
        CHECK(str(model.info(item))
                  .find("Chip: PS8830\nCustomer: AMD\nLoader: With Bootloader 1.0.1\n"
                        "Project: PS8830 retimer only generic project 20211025")
              != std::string::npos);
    }
}

// The checksum of Nuvoton firmware: a CRC32 without its last inversion and with the bits in reverse order
static UINT32 nuvotonChecksum(const std::string & data)
{
    const UINT32 crc = ~(UINT32)crc32(0, reinterpret_cast<const UINT8*>(data.data()), (uInt)data.size());
    UINT32 reversed = 0;
    for (int i = 0; i < 32; i++)
        reversed |= ((crc >> i) & 1) << (31 - i);
    return reversed;
}

TEST_CASE("Nuvoton controller firmware has one of two headers, and its checksums are checked when it has them")
{
    struct Case {
        UINT16 type; // 0 for the header without checksums
        bool checksums;
        int damage; // Where a bit is changed, or -1
        bool item;
        const char* info;
    };
    const Case cases[] = {
        { 0xAB1E, true, -1, true,
          "Load address: 10070000h\nEntry point: 100701F5h\nFirmware size: 2000h (8192)\nHeader checksum: valid\n"
          "Firmware checksum: valid" },
        { 0xAB1E, true, 0x1000, true, "Header checksum: valid\nFirmware checksum: invalid" },
        { 0xAB1E, true, 0x09, false, "" }, // The checksum of the header is needed to tell it apart
        { 0x54E1, false, -1, true, "Firmware size: 2000h (8192)\nVersion: azalea_v3.4.113376-ec:55046b,os" },
        { 0, false, -1, true, "Load address: 10070000h\nEntry point: 100701F5h\nFirmware size: 2000h (8192)" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string header(cases[i].type != 0 ? 0x40 : 0xC0, '\0');
        std::string code(0x2000, '\x5A');
        put(header, 0, 0x2A3B4D5E, 4);
        if (cases[i].type != 0) {
            put(header, 4, cases[i].type, 2);
            put(header, 9, 0x10070000, 4);
            put(header, 13, 0x100701F5, 4);
            put(header, 21, code.size() - 0x41, 4); // The last byte the checksum covers
            put(header, 25, code.size(), 4);
        }
        else {
            put(header, 4, 0x0B09, 4);
            put(header, 8, 0x10070000, 4);
            put(header, 12, 0x100701F5, 4);
            put(header, 16, code.size(), 4);
        }
        if (cases[i].type == 0x54E1) {
            put(code, 0x140, 0xCE778899, 4);
            code.replace(0x144, 32, std::string("azalea_v3.4.113376-ec:55046b,os\0", 32));
            put(code, 0x16C, 0xCEAABBDD, 4);
        }
        if (cases[i].checksums) {
            put(header, 0x38, nuvotonChecksum(header.substr(0, 0x38)), 4);
            put(header, 0x3C, nuvotonChecksum(code.substr(0, code.size() - 0x40)), 4);
        }
        std::string firmware = header + code;
        if (cases[i].damage >= 0)
            firmware[cases[i].damage] ^= 1;
        TreeModel model;
        FfsParser parser(&model);
        const UModelIndex item = parseOneController(model, parser, firmware);
        REQUIRE(item.isValid() == cases[i].item);
        CHECK(hasMessage(parser, "Nuvoton controller firmware checksum is invalid") == (i == 1));
        if (!cases[i].item)
            continue;
        CHECK(model.subtype(item) == Subtypes::EmbeddedControllerFirmware);
        CHECK(str(model.name(item)) == "Nuvoton controller firmware");
        CHECK(str(model.text(item)) == (cases[i].type == 0x54E1 ? "azalea_v3.4.113376-ec:55046b,os" : ""));
        CHECK(model.headerSize(item) == header.size());
        CHECK(model.bodySize(item) == code.size());
        CHECK(str(model.info(item)).find(cases[i].info) != std::string::npos);
    }
}

// The signature of the test firmware below, made with the key of manifestKeyModulus
static const char* asusSignature =
    "3003018C21AB20F6DCD7502E3866D5989E7B9D97E7936C71EAAC1F4177CEC816A3F643E472E4F5B4DD61A05CFF383187"
    "EB39BD841205F34C6074E1134FB643EF35D31031B9E6042F2AC29E38D8269DD071B18EE9E9FD5D7E69EF827712F34DD9"
    "1C9D0791029511E56D86BDC0164F6511B8B97FFF667DE661265F3D2D04391DDEF8D28E342D56E7BB9137C00F7726ADFB"
    "F48CF281604D3643158FF7357ADBE6B04AA0E98865A029E6843CAACB149DE674DB6AB0C5545317941511C7E7CDE9AAAB"
    "5152A216E0CA2B66128CB0388B6E3C2970754A5C9B29E11A3221F01EC68ACE88495EC66D8E6FEE860D8B2CC47CC708AA"
    "41BE5B4B5EDAA8378046380A8C4D2943";

TEST_CASE("The parts of ASUS controller firmware have a signature, a checksum or a hash behind their data")
{
    struct Case {
        const char* part;
        int damage; // Where a bit is changed, or -1
        bool item;
        const char* info;
    };
    const Case cases[] = {
        { "KTLR", -1, true,
          "Part: KTLR\nLoad address: 2004B0E0h\nData size: 1000h (4096)\nFlags: 00000020h\nVersion: 1.2.3.4\n"
          "Hash: valid\nSignature: valid" },
        { "KTLR", 0x800, true, "Hash: invalid\nSignature: invalid" },
        { "KTLR", 0x1022, false, "" }, // The size of what is behind the data
        { "6953", -1, true,
          "Part: 6953\nLoad address: 2004B0E0h\nData size: 1000h (4096)\nFlags: FFFFFFFFh\nChecksum: " },
        { "6953", 0x800, true, "h, invalid" },
        { "5911", -1, true, "Flags: FFFFFFFFh\nHash: valid" },
        { "5911", 0x800, true, "Hash: invalid" },
        { "5912", -1, false, "" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const std::string part = cases[i].part;
        std::string firmware(0x20, '\xFF');
        firmware.replace(0, 4, part);
        put(firmware, 4, 0x2004B0E0, 4);
        put(firmware, 8, 0x20, 4);
        put(firmware, 12, 0x1000, 4);
        if (part == "KTLR") {
            put(firmware, 0x10, 0x20, 4);
            put(firmware, 0x14, 0x0000000400030201ULL, 8);
            put(firmware, 0x1C, 0, 4);
        }
        firmware += std::string(0x1000, '\x5A');
        std::string hash(SHA256_HASH_SIZE, '\0');
        sha256(firmware.data(), (unsigned long)firmware.size(), &hash[0]);
        if (part == "KTLR") {
            const std::string key =
                bytesOfHex("3082010A0282010100") + bytesOfHex(manifestKeyModulus) + bytesOfHex("0203010001");
            firmware += bytesOfHex("07693E02")
                + bytesOfHex("10002000")
                + hash
                + bytesOfHex("02000E01")
                + key
                + bytesOfHex("20000001")
                + bytesOfHex(asusSignature);
        }
        else if (part == "6953") {
            std::string checksum(4, '\0');
            const UINT8* data = reinterpret_cast<const UINT8*>(firmware.data()) + 0x20;
            put(checksum, 0, crc32(0, data, 0x1000), 4);
            firmware += checksum;
        }
        else {
            firmware += hash;
        }
        if (cases[i].damage >= 0)
            firmware[cases[i].damage] ^= 1;
        TreeModel model;
        FfsParser parser(&model);
        const UModelIndex item = parseOneController(model, parser, firmware);
        REQUIRE(item.isValid() == cases[i].item);
        if (!cases[i].item)
            continue;
        CHECK(model.subtype(item) == Subtypes::UnknownControllerFirmware);
        CHECK(str(model.name(item)) == "ASUS controller firmware");
        CHECK(str(model.text(item)) == part);
        CHECK(model.headerSize(item) == 0x20);
        CHECK(model.bodySize(item) == 0x1000);
        CHECK(model.tailSize(item) == firmware.size() - 0x1020);
        CHECK(str(model.info(item)).find(cases[i].info) != std::string::npos);
        CHECK(hasMessage(parser, "ASUS controller firmware hash is invalid") == (i == 1 || i == 6));
        CHECK(hasMessage(parser, "ASUS controller firmware signature is invalid") == (i == 1));
        CHECK(hasMessage(parser, "ASUS controller firmware checksum is invalid") == (i == 4));
        CHECK((str(parser.getSecurityInfo()).find("RSA public key:") != std::string::npos) == (part == "KTLR"));
    }
}

TEST_CASE("The area table in front of Huawei controller firmware is an item with its hash checked")
{
    for (int i = 0; i < 3; i++) {
        CAPTURE(i);
        std::string table(0x1000, '\xFF');
        table.replace(0, 0x44, std::string(0x44, '\0'));
        table.replace(0, 8, std::string("\xE1\0area\x20\x01", 8));
        put(table, 0x28, 3, 4);
        put(table, 0x2C, 0x80000, 4);
        put(table, 0x30, 0x5D000, 4);
        sha256(table.data(), 0x44, &table[0x44]);
        if (i == 1)
            table[0x2C] ^= 1;
        else if (i == 2)
            table[4] = 'i'; // In the signature
        TreeModel model;
        FfsParser parser(&model);
        const UModelIndex item = parseOneController(model, parser, table);
        REQUIRE(item.isValid() == (i < 2));
        CHECK(hasMessage(parser, "Huawei controller area table hash is invalid") == (i == 1));
        if (i == 2)
            continue;
        CHECK(model.subtype(item) == Subtypes::EmbeddedControllerFirmware);
        CHECK(str(model.name(item)) == "Huawei controller area table");
        CHECK(model.headerSize(item) == 0x64);
        CHECK(model.fullSize(item) == 0x1000);
        CHECK(str(model.info(item))
                  .find(std::string("Distance between copies: 5D000h\nHash: ") + (i == 0 ? "valid" : "invalid"))
              != std::string::npos);
    }
}

TEST_CASE("Huawei controller firmware has two hashes, or two signatures when it holds a key")
{
    struct Case {
        bool hasKey;
        int damage; // Where a bit is changed, or -1
        bool item;
        const char* info;
    };
    const Case cases[] = {
        { false, -1, true, "Firmware size: 1F7C4h (128964)\nFirmware hash: valid\nHeader hash: valid" },
        { false, 0x9000, true, "Firmware hash: invalid\nHeader hash: valid" },
        { false, 0x700, true,
          "Firmware hash: invalid\nHeader hash: invalid" }, // The first hash covers the header too
        { true, -1, true, "Firmware signature: invalid\nHeader signature: invalid" },
        { false, 0x2A, false, "" }, // In the size, which is then larger than any controller's
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string firmware(0x20000, '\x5A');
        firmware.replace(0, 0x83C, std::string(0x83C, '\0'));
        firmware.replace(0, 8, std::string("\xE1\0image\x01", 8));
        put(firmware, 0x28, firmware.size() - 0x2C, 4);
        if (cases[i].hasKey) {
            firmware.replace(0x4AC, 0x180, std::string(0x180, '\xFB'));
            firmware.replace(0x62C, 4, std::string("\0\1\0\1", 4));
            firmware.replace(0x6B8, 0x180, std::string(0x180, '\xFD'));
            firmware.replace(0x838, 4, std::string("\0\1\0\1", 4));
        }
        else {
            sha256(&firmware[0x630], 0x20C, &firmware[0x22C]);
            sha256(&firmware[0x22C], (unsigned long)firmware.size() - 0x22C, &firmware[0x2C]);
        }
        if (cases[i].damage >= 0)
            firmware[cases[i].damage] ^= 0x40;
        TreeModel model;
        FfsParser parser(&model);
        const UModelIndex item = parseOneController(model, parser, firmware);
        REQUIRE(item.isValid() == cases[i].item);
        if (!cases[i].item)
            continue;
        CHECK(model.subtype(item) == Subtypes::EmbeddedControllerFirmware);
        CHECK(str(model.name(item)) == "Huawei controller firmware");
        CHECK(model.headerSize(item) == 0x83C);
        CHECK(model.fullSize(item) == firmware.size());
        CHECK(str(model.info(item)).find(cases[i].info) != std::string::npos);
        CHECK(hasMessage(parser, "Huawei controller firmware hash is invalid") == (i == 1 || i == 2));
        CHECK(hasMessage(parser, "Huawei controller firmware signature is invalid") == (i == 3));
        CHECK((str(parser.getSecurityInfo()).find("RSA public key of the firmware:") != std::string::npos)
              == cases[i].hasKey);
    }
}

TEST_CASE("The name of ITE controller firmware tells that the chip is a Super I/O")
{
    TreeModel model;
    FfsParser parser(&model);
    const std::string firmware = iteFirmware("IT863X-ESIO-ITE Tech. Inc.", 0x8000);
    REQUIRE(parser.parse(imageWithControllerFirmware(std::string(0x1000, '\xFF') + firmware)) == U_SUCCESS);
    const UModelIndex item = firstItem(model, Types::ControllerFirmware);
    REQUIRE(item.isValid());
    CHECK(model.subtype(item) == Subtypes::SuperIoControllerFirmware);
    CHECK(model.text(item) == UString("IT863X-ESIO-ITE Tech. Inc."));
}

TEST_CASE("ITE controller firmware doesn't end at other firmware inside its code")
{
    std::string block =
        std::string("\x03\0\xEA\xAC", 4) + tiBlockHeader(12, 0x800) + tiConfiguration(0x17EF, 0xA5D7);
    std::string hash(SHA256_HASH_SIZE, '\0');
    sha256(block.data(), (unsigned long)block.size(), &hash[0]);
    block += hash;
    // Firmware of its own starts at a multiple of 4 KB, counted from the start of the one in front of it
    std::string code = iteFirmware("ITE EC-V14.4", 0x8000);
    code.replace(0x3B01, block.size(), block);
    code.replace(0x4B01, block.size(), block);
    for (int i = 0; i < 2; i++) {
        CAPTURE(i);
        const UByteArray image =
            imageWithControllerFirmware(std::string(0x41, '\x11') + code + (i == 0 ? "" : block));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK(countItems(model, Types::ControllerFirmware) == i + 1);
        const UModelIndex item = firstItem(model, Types::ControllerFirmware);
        REQUIRE(item.isValid());
        CHECK(model.subtype(item) == Subtypes::EmbeddedControllerFirmware);
        CHECK(model.bodySize(item) == code.size());
    }
}

// The footer of Infineon USB-C controller firmware
static std::string infineonFooter(const UINT32 start, const UINT32 size, const UINT32 index)
{
    std::string footer(0x5C, '\0');
    put(footer, 0, start + 0x500, 4);
    put(footer, 4, size - 0x500, 4);
    put(footer, 8, (start << 8) - 1, 4);
    put(footer, 12, start, 4);
    put(footer, 16, size, 4);
    put(footer, 20, index, 4);
    footer.replace(0x56, 6, "FI\x12\x34\x56\x78");
    return footer;
}

// Infineon USB-C controller firmware without the address in front and the footer behind it
static std::string infineonFirmware(const char* vendor, const size_t size)
{
    std::string firmware(size, '\x47');
    firmware.replace(0, 0x50, std::string(0x50, '\0'));
    firmware.replace(0, 8, std::string("FI\x03\0\0\x06\0\x05", 8));
    firmware.replace(0x28, 4, "CSDP");
    firmware.replace(0x34, std::string(vendor).size(), vendor);
    return firmware;
}

TEST_CASE("Infineon USB-C controller firmware ends with its footer")
{
    const std::string start = bytesOfHex("00180000");
    const std::string firmware = infineonFirmware("Infineon", 0x1000 - 4);
    for (int i = 0; i < 3; i++) {
        CAPTURE(i);
        std::string file = start + firmware + std::string(0x324, '\x21');
        // The footer of other firmware doesn't count
        file += infineonFooter(i == 1 ? 0x1900 : 0x1800, 0x1000, 0);
        const std::string before = i == 2 ? start + firmware : std::string();
        const UByteArray image = imageWithControllerFirmware(before + file);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        REQUIRE(countItems(model, Types::ControllerFirmware) == (i == 1 ? 0 : 1));
        CHECK(ParserInvariants(&model).verify(image).empty());
        if (i == 1)
            continue;
        const UModelIndex item = firstItem(model, Types::ControllerFirmware);
        CHECK(model.subtype(item) == Subtypes::UsbcControllerFirmware);
        CHECK(model.name(item) == UString("Infineon USB-C controller firmware"));
        CHECK(model.text(item).isEmpty());
        CHECK(model.base(item) == before.size());
        CHECK(model.bodySize(item) == 0x1324);
        CHECK(model.tailSize(item) == 0x5C);
        CHECK(str(model.info(item))
                  .find("Vendor: Infineon\nStart address: 1800h\nCode size: B00h (2816)\n"
                        "Firmware size: 1000h (4096)\nFirmware index: 0")
              != std::string::npos);
    }
}

TEST_CASE("A flash image of an Infineon USB-C controller shows its two firmwares and ends with their footers")
{
    std::string block(0x20000, '\0');
    block.replace(0, 0x100, std::string(0x100, '\x20'));
    const std::string first = infineonFirmware("Infineon", 0x6338);
    const std::string second = infineonFirmware("Framework", 0x13A34);
    block.replace(0x200, first.size(), first);
    block.replace(0x6700, second.size(), second);
    block.replace(0x20000 - 0x180, 0x5C, infineonFooter(0x6700, 0x13A34, 1));
    block.replace(0x20000 - 0x80, 0x5C, infineonFooter(0x200, 0x6338, 0));
    const UByteArray image = imageWithControllerFirmware(std::string(0x1000, '\x11') + block);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex item = firstItem(model, Types::ControllerFirmware);
    REQUIRE(item.isValid());
    CHECK(model.name(item) == UString("Infineon USB-C controller flash"));
    CHECK(model.text(item).isEmpty());
    CHECK(str(model.info(item)).find("Vendor: Framework") != std::string::npos);
    CHECK(model.base(item) == 0x1000);
    CHECK(model.bodySize(item) == 0x20000 - 0x180);
    CHECK(model.tailSize(item) == 0x180);
    const char* const names[] = { "Boot code", "Infineon USB-C controller firmware", "Padding",
                                  "Infineon USB-C controller firmware", "Padding" };
    REQUIRE(model.rowCount(item) == 5);
    for (int i = 0; i < 5; i++)
        CHECK(model.name(model.index(i, 0, item)) == UString(names[i]));
    CHECK(model.bodySize(model.index(0, 0, item)) == 0x200);
    CHECK(model.bodySize(model.index(3, 0, item)) == 0x13A34);
    CHECK(model.text(model.index(3, 0, item)).isEmpty());
    // Each firmware has the fields of its own footer
    CHECK(str(model.info(model.index(1, 0, item)))
              .find("Vendor: Infineon\nStart address: 200h\nCode size: 5E38h (24120)\n"
                    "Firmware size: 6338h (25400)\nFirmware index: 0")
          != std::string::npos);
    CHECK(str(model.info(model.index(3, 0, item)))
              .find("Vendor: Framework\nStart address: 6700h\nCode size: 13534h (79156)\n"
                    "Firmware size: 13A34h (80436)\nFirmware index: 1")
          != std::string::npos);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

// SMSC keyboard controller firmware: the size of the code and the sum of its bytes in front of the code
static std::string smscKeyboardFirmware(const std::string & start, const size_t size)
{
    const std::string code = start + std::string(size - start.size(), '\x9B');
    std::string firmware(4, '\0');
    put(firmware, 0, size, 2);
    put(firmware, 2, sumOfBytes(code, 0, size) & 0xFFFF, 2);
    return firmware + code;
}

static std::string smscKeyboardMainFirmware()
{
    std::string start = bytesOfHex("02005E020BA2000000000002");
    start += bytesOfHex("0BE80000000000020CA300000000000208270000000000020828000000000002");
    start += std::string(0x40, '\x22') + "09/02/09 patek    Copyright 2003 - 2008 by Hewlett-Packard Company";
    return smscKeyboardFirmware(start, 0xFB5C);
}

static const char smscKeyboardLoaderStart[] = "02FF1000000000000000000000000000";
static const char smscKeyboardSamsungStart[] = "75816F12F819E4F8907F1DE030E20280";

// Insyde's version table without its later fields
static std::string insydeVersionTable()
{
    std::string table(0x60, '\0');
    table.replace(0, 14, "$BVDT$\x14\x04\x03$\x16\x57\x25$", 14);
    table.replace(0x0E, 4, "F.37");
    table.replace(0x26, 10, "$SharkBay7");
    table.replace(0x40, 14, "$CCB.03.52.31.");
    return table;
}

// The table with the fields newer firmware has behind a blank space, the last two of which can be missing
static std::string insydeLongVersionTable(const bool withEsrt, const bool withEnd)
{
    std::string table = insydeVersionTable();
    table.resize(0x12F, '\xFF');
    table += std::string("$BME$\0\x10\0\0\0\x10\0\0$\0\0\0\0\0\0\0\0$", 23)
        + std::string(9, '\xFF')
        + std::string("$_MSC_VER=\x40\x06", 12);
    if (withEsrt)
        table += std::string("$RDATE\x14\x04\x03$ESRT\x07\x03\0\0", 18)
            + std::string("\xC1\xDC\xF7\xB5\x8C\x56\xF8\x50\xA4\xDD\xE3\x9D\x1F\x93\xFD\xA1", 16);
    if (withEnd) {
        const UINT32 size = (UINT32)table.size() + 14;
        table += std::string(4, '\0') + "$ENDOFBVDT";
        put(table, (UINT32)table.size() - 14, size, 4);
    }
    return table;
}

TEST_CASE("Insyde's version table is an item that ends at the blank bytes which align what follows its fields")
{
    const struct {
        std::string table;
        bool withEsrt;
        char filler; // Follows the fields
        UINT32 size;
    } cases[] = {
        { insydeVersionTable(), false, '\xFF', 0x60 },
        { insydeLongVersionTable(false, false), false, '\xFF', 0x160 },
        { insydeLongVersionTable(false, false) + std::string("$PRODEX184\0", 11), false, '\xFF', 0x170 },
        { insydeLongVersionTable(false, true), false, '\xFF', 0x170 },
        { insydeLongVersionTable(true, true), true, '\xFF', 0x190 },
        { insydeLongVersionTable(true, true), true, 'x', 0x18B },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = imageWithControllerFirmware(
            std::string(0x123, '\x11') + cases[i].table + std::string(0x80, cases[i].filler));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        REQUIRE(countItems(model, Types::VendorData) == 1);
        const UModelIndex index = firstItem(model, Types::VendorData);
        CHECK(model.subtype(index) == Subtypes::InsydeVendorData);
        CHECK(model.name(index) == UString("Insyde version table"));
        CHECK(model.text(index) == UString("F.37"));
        CHECK(model.base(index) == 0x123);
        CHECK(model.fullSize(index) == cases[i].size);
        const std::string info = str(model.info(index));
        CHECK(info.find("Version: F.37\nProduct: SharkBay7\nCore version: CCB.03.52.31.\n"
                        "Build date: 03.04.2014 16:57:25\n")
              != std::string::npos);
        CHECK((info.find("ESRT GUID: B5F7DCC1-568C-50F8-A4DD-E39D1F93FDA1\nESRT version: 307h (775)\n")
               != std::string::npos)
              == cases[i].withEsrt);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

// A record of Insyde's DMI store: a field of an SMBIOS structure, its state and its value
static std::string dmiRecord(const UINT8 type, const UINT8 field, const bool valid, const std::string & value)
{
    std::string record(5, '\0');
    record[0] = (char)type;
    record[1] = (char)field;
    record[2] = valid ? '\xFF' : '\0';
    record += value;
    put(record, 3, record.size(), 2);
    return record;
}

TEST_CASE("Insyde's DMI store is a table of the SMBIOS fields that were changed")
{
    const std::string records = dmiRecord(1, 7, false, "OLD")
        + dmiRecord(1, 7, true, "NEWER")
        + dmiRecord(0x0B, 5, true, "text ")
        + dmiRecord(1, 8, true, std::string("\x33\x22\x11\0\x55\x44\x77\x66\x88\x99\xAA\xBB\xCC\xDD\xEE\xFF", 16))
        + dmiRecord(0x7E, 9, true, "x\x01");
    std::string badState = records;
    badState[2] = '\x7F';
    std::string badSize = records;
    badSize[3] = '\x04';
    std::string notBlank = records;
    notBlank.resize(0x800, '\xFF');
    notBlank += 'x';
    const struct {
        std::string records;
        int tables;
        int children;
    } cases[] = { { records, 1, 6 }, { "", 1, 0 }, { badState, 0, 0 }, { badSize, 0, 0 }, { notBlank, 0, 0 } };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string store = "$DMI" + cases[i].records;
        store.resize(0x1000, '\xFF');
        const UByteArray image = imageWithControllerFirmware(std::string(0x20, '\x11') + store);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK(messageCount(parser, "") == 0);
        REQUIRE(countItems(model, Types::DirectoryTable) == cases[i].tables);
        if (cases[i].tables == 0)
            continue;
        const UModelIndex index = firstItem(model, Types::DirectoryTable);
        CHECK(str(model.name(index)) == "Insyde DMI store");
        CHECK(model.base(index) == 0x20);
        CHECK(model.headerSize(index) == 4);
        CHECK(model.fullSize(index) == 0x1000);
        CHECK(str(model.info(index)).find(i == 0 ? "Records: 5\nReplaced records: 1" : "Records: 0\n")
              != std::string::npos);
        REQUIRE(model.rowCount(index) == cases[i].children);
        if (cases[i].children == 0)
            continue;
        // The value is text, a UUID or else bytes
        const struct {
            const char* name;
            const char* value;
        } expected[] = { { "System serial number", "OLD" },
                         { "System serial number", "NEWER" },
                         { "OEM string", "text " },
                         { "System UUID", "00112233-4455-6677-8899-AABBCCDDEEFF" },
                         { "DMI record", "7801" } };
        for (int row = 0; row < 5; row++) {
            const UModelIndex record = model.index(row, 0, index);
            CHECK(str(model.name(record)) == expected[row].name);
            CHECK((str(model.info(record)) + "\n").find(std::string("\nValue: ") + expected[row].value + "\n")
                  != std::string::npos);
        }
        const UModelIndex old = model.index(0, 0, index);
        CHECK(str(model.info(old)).find("SMBIOS structure type: 1\nField offset: 7h\nState: 00h (replaced)")
              != std::string::npos);
        CHECK(model.headerSize(old) == 5);
        CHECK(model.body(old) == toBytes("OLD"));
        CHECK(str(model.info(model.index(1, 0, index))).find("State: FFh (valid)") != std::string::npos);
        CHECK(model.type(model.index(5, 0, index)) == Types::Padding);
    }
}

TEST_CASE("Insyde's version table shows a date only when it has one, and no text in code is such a table")
{
    std::string table = insydeVersionTable();
    table.replace(6, 3, std::string(3, '\0'));
    table.replace(10, 3, std::string(3, '\0'));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(imageWithControllerFirmware(table)) == U_SUCCESS);
    REQUIRE(countItems(model, Types::VendorData) == 1);
    CHECK(str(model.info(firstItem(model, Types::VendorData))).find("Build date") == std::string::npos);

    const UINT32 separators[] = { 5, 9, 0x0D, 0x26 };
    for (size_t i = 0; i < sizeof(separators) / sizeof(separators[0]); i++) {
        CAPTURE(i);
        std::string text = insydeVersionTable();
        text[separators[i]] = 'x';
        TreeModel other;
        FfsParser otherParser(&other);
        REQUIRE(otherParser.parse(imageWithControllerFirmware(text)) == U_SUCCESS);
        CHECK(countItems(other, Types::VendorData) == 0);
    }
}

TEST_CASE("Lenovo's vital product data shows the IDs of the BIOS and of the controller firmware")
{
    for (int i = 0; i < 3; i++) {
        CAPTURE(i);
        std::string block(0x200, '\xFF');
        block.replace(0, 22, std::string("\xAA\x55VPD\0RESERVEN24ET59W ", 22));
        block.replace(0x1A, 8, i == 0 ? std::string("\x01\0\0\0\x01\0\0\0", 8) : std::string("N1AHT10W"));
        if (i == 2)
            block[6] = 'x';
        const UByteArray image = imageWithControllerFirmware("data" + block + "data");
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        REQUIRE(countItems(model, Types::VendorData) == (i == 2 ? 0 : 1));
        if (i == 2)
            continue;
        const UModelIndex index = firstItem(model, Types::VendorData);
        CHECK(model.subtype(index) == Subtypes::LenovoVendorData);
        CHECK(model.name(index) == UString("Lenovo vital product data"));
        CHECK(model.text(index) == UString("N24ET59W"));
        CHECK(model.fullSize(index) == 0x200);
        CHECK(str(model.info(index)).find("BIOS ID: N24ET59W\n") != std::string::npos);
        CHECK((str(model.info(index)).find("Controller firmware ID: N1AHT10W\n") != std::string::npos)
              == (i == 1));
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("Lenovo's vital product data at the end of its data is shorter")
{
    std::string block(0x30, '\xFF');
    block.replace(0, 22, std::string("\xAA\x55VPD\0RESERVEHJET74WW\x01", 22));
    TreeModel model;
    FfsParser parser(&model);
    const UByteArray image = toBytes(ffsVolume(std::vector<std::string>(), 0x1000) + "data" + block);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    REQUIRE(countItems(model, Types::VendorData) == 1);
    CHECK(model.fullSize(firstItem(model, Types::VendorData)) == 0x30);
    CHECK(model.text(firstItem(model, Types::VendorData)) == UString("HJET74WW"));
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("Lenovo's flash map is a table with an item for every range")
{
    for (int i = 0; i < 4; i++) {
        CAPTURE(i);
        std::string map(0x1000, '\xFF');
        map.replace(0, 8, std::string("LADDR\0\0\0", 8));
        put(map, 8, 0x1000, 4);
        put(map, 12, 0x2000, 4);
        put(map, 16, 0x3000, 4);
        put(map, 20, 0, 4);
        if (i == 1) // Data behind the end of the list
            map[0x800] = 'x';
        if (i == 2) // No ranges
            map.replace(8, 16, std::string(16, '\xFF'));
        if (i == 3) // No end
            map.replace(8, 0xFF8, std::string(0xFF8, '\x11'));
        const UByteArray image = imageWithControllerFirmware("data" + map + "data");
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        REQUIRE(countItems(model, Types::DirectoryTable) == (i == 0 ? 1 : 0));
        if (i != 0)
            continue;
        const UModelIndex index = firstItem(model, Types::DirectoryTable);
        CHECK(model.subtype(index) == Subtypes::LenovoFlashMap);
        CHECK(model.name(index) == UString("Lenovo flash map"));
        CHECK(model.fullSize(index) == 0x1000);
        CHECK(str(model.info(index)).find("Entry count: 2") != std::string::npos);
        REQUIRE(model.rowCount(index) == 3);
        const UModelIndex first = model.index(0, 0, index);
        CHECK(model.type(first) == Types::DirectoryTableEntry);
        CHECK(model.name(first) == UString("Flash range"));
        CHECK(str(model.info(first)).find("Range offset: 1000h\nRange size: 2000h (8192)") != std::string::npos);
        CHECK(str(model.info(model.index(1, 0, index))).find("Range offset: 3000h\nRange size: 0h (0)")
              != std::string::npos);
        CHECK(model.type(model.index(2, 0, index)) == Types::Padding);
    }
}

// An entry of Lenovo's table of areas
static std::string lenovoArea(const char* name, const UINT16 pages, const UINT32 offset, const UINT32 dataOffset)
{
    std::string entry = std::string(name) + std::string(12, '\0');
    put(entry, 4, 0x1D, 2);
    put(entry, 6, pages, 2);
    put(entry, 8, offset, 4);
    put(entry, 12, dataOffset, 4);
    return entry;
}

TEST_CASE("Lenovo's table of areas is a table with an item for every area and its data")
{
    const std::string ibb = lenovoArea("_IBB", 0x400, 0x3C00000, 0x1000);
    const std::string dxe = lenovoArea("_DXE", 0xDD0, 0x2CD0000, 0x2000);
    const std::string end(16, '\xFF');
    const struct {
        std::string entries;
        int areas; // 0 when there is no table
    } cases[] = {
        { ibb + dxe + end, 2 },
        { ibb + dxe + lenovoArea("_CMP", 0, 0, 0x3000) + end, 3 },
        { ibb + end, 0 },
        { dxe + ibb + end, 0 },
        { ibb + dxe + std::string(16, '\0'), 0 },                    // No end
        { ibb + lenovoArea("_DXE", 1, 0x2CD0000, 0x1100) + end, 0 }, // Both areas have the same data
        { ibb + lenovoArea("_DXE", 1, 0x2CD0000, 0x9000) + end, 0 }, // The data isn't there
        { ibb + lenovoArea("_DXE", 1, 0x2CD0010, 0x2000) + end, 0 }, // Not at a page
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string table = cases[i].entries + std::string(0x8000 - cases[i].entries.size(), '\xFF');
        for (int j = 1; j <= 3; j++)
            table.replace(j * 0x1000, 0x200, std::string(0x200, (char)('0' + j)));
        const UByteArray image = toBytes(ffsVolume(std::vector<std::string>(), 0x1000) + table);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        REQUIRE(countItems(model, Types::DirectoryTable) == (cases[i].areas != 0 ? 1 : 0));
        if (cases[i].areas == 0)
            continue;
        const UModelIndex index = firstItem(model, Types::DirectoryTable);
        CHECK(model.subtype(index) == Subtypes::LenovoAreaTable);
        CHECK(model.name(index) == UString("Lenovo area table"));
        CHECK(model.fullSize(index) == (UINT32)cases[i].areas * 0x1000 + 0x200);
        CHECK(str(model.info(index)).find(str(usprintf("Entry count: %u", cases[i].areas))) != std::string::npos);
        // The entries, then blank data and the data of an area in turn
        REQUIRE(model.rowCount(index) == 3 * cases[i].areas);
        const UModelIndex first = model.index(0, 0, index);
        CHECK(model.type(first) == Types::DirectoryTableEntry);
        CHECK(model.name(first) == UString("_IBB"));
        CHECK(str(model.info(first))
                  .find("Area offset: 3C00000h\nArea size: 400000h (4194304)\n"
                        "Data offset: 1000h\nUnknown: 1Dh")
              != std::string::npos);
        const UModelIndex data = model.index(cases[i].areas + 3, 0, index);
        CHECK(model.type(data) == Types::VendorData);
        CHECK(model.subtype(data) == Subtypes::LenovoVendorData);
        CHECK(model.name(data) == UString("_DXE data"));
        CHECK(model.base(data) == 0x3000);
        CHECK(model.body(data) == toBytes(std::string(0x200, '2')));
    }
}

TEST_CASE("AMI's ROM layout is a table with an item for every area of the image")
{
    const std::string guid("\xC1\xDC\xF7\xB5\x8C\x56\xF8\x50\xA4\xDD\xE3\x9D\x1F\x93\xFD\xA1", 16);
    for (int i = 0; i < 4; i++) {
        CAPTURE(i);
        std::string table("ROML\x01\0\0\0\x28\0\0\0\x02\0\0\0", 16);
        table += guid + std::string("\0\0\xE0\xFF\0\0\0\0\0\x10\0\0\0\0\x02\0\0\0\0\0\x0A\x02\0\0", 24);
        table += std::string(16, '\0') + std::string("\0\0\0\0\0\0\0\0\0\x30\0\0\0\x10\0\0\x01\0\0\0\0\0\0\0", 24);
        if (i == 1) // More entries than there are
            table[12] = '\x7F';
        if (i == 2) // Another version
            table[4] = '\x02';
        if (i == 3) // Another entry size
            table[8] = '\x30';
        const UByteArray image = toBytes(ffsVolume(std::vector<std::string>(), 0x1000) + table);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        REQUIRE(countItems(model, Types::DirectoryTable) == (i == 0 ? 1 : 0));
        if (i != 0)
            continue;
        const UModelIndex index = firstItem(model, Types::DirectoryTable);
        CHECK(model.subtype(index) == Subtypes::AmiRomLayout);
        CHECK(model.name(index) == UString("AMI ROM layout"));
        CHECK(model.header(index).size() == 0x10);
        CHECK(str(model.info(index)).find("Version: 1\nEntry size: 28h (40)\nEntry count: 2")
              != std::string::npos);
        REQUIRE(model.rowCount(index) == 2);
        const UModelIndex first = model.index(0, 0, index);
        CHECK(model.type(first) == Types::DirectoryTableEntry);
        CHECK(model.name(first) == UString("B5F7DCC1-568C-50F8-A4DD-E39D1F93FDA1"));
        CHECK(str(model.info(first))
                  .find("GUID: B5F7DCC1-568C-50F8-A4DD-E39D1F93FDA1\nAddress: FFE00000h\n"
                        "Area offset: 1000h\nArea size: 20000h (131072)\nType: 0h (volume)\n"
                        "Attributes: 0000020Ah")
              != std::string::npos);
        const UModelIndex second = model.index(1, 0, index);
        CHECK(model.name(second) == UString("Unnamed area"));
        CHECK(str(model.info(second)).find("Type: 1h (data)\n") != std::string::npos);
    }
}

TEST_CASE("Nothing from ASUS's backup store, which holds serial numbers, gets into the texts")
{
    std::string block(0x1000, '\xFF');
    block.replace(0, 24, "ASUSBKP$SIFSSERIALNUMBER");
    const UByteArray image = imageWithControllerFirmware("data" + block + "data");
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    REQUIRE(countItems(model, Types::VendorData) == 1);
    const UModelIndex index = firstItem(model, Types::VendorData);
    CHECK(model.subtype(index) == Subtypes::AsusVendorData);
    CHECK(model.name(index) == UString("ASUS backup store"));
    CHECK(model.text(index).isEmpty());
    CHECK(model.fullSize(index) == 0x1000);
    CHECK(str(model.info(index)).find("SERIAL") == std::string::npos);
    CHECK(str(parser.getSecurityInfo()).find("SERIAL") == std::string::npos);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

// A legacy option ROM of two blocks whose bytes sum up to 0
static std::string optionRom(const UINT8 baseClass)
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

// A name in the place of a GUID, whose ninth byte is FFh
static std::string phoenixName(const std::string & name)
{
    std::string field = name;
    field.resize(15, '\0');
    field.insert(8, 1, '\xFF');
    return field;
}

static std::string phoenixFile(const std::string & name, const UINT8 type, const std::string & body,
                               const UINT8 attributes = 0)
{
    std::string header(8, '\0');
    header[0] = '\xF8';
    header[1] = (char)attributes;
    put(header, 4, 0x18 + body.size(), 3);
    header[7] = (char)type;
    header += name;
    UINT8 headerSum = 0xF8; // Doesn't count
    for (size_t i = 0; i < header.size(); i++)
        headerSum = (UINT8)(headerSum - (UINT8)header[i]);
    UINT8 dataSum = 0;
    for (size_t i = 0; i < body.size(); i++)
        dataSum = (UINT8)(dataSum - (UINT8)body[i]);
    header[2] = (char)headerSum;
    header[3] = type == EFI_FV_FILETYPE_PAD ? '\0' : (char)dataSum;
    return header + body;
}

// What a range of the flash holds, by the GUID it has in the directory of older Phoenix firmware
static const char phoenixFilesGuid[] = "BA1FD9FE7BD3EA4E87292EF29FB37A78";
static const char phoenixDataGuid[] = "630FAEF68C5F1643A2EA76B9AF762756";
static const char phoenixBlocksGuid[] = "FDE821FD2525954ABB9047EC5763FF9E";
static const char phoenixDefaultsGuid[] = "D01023C054D73945B0CF9F9F2618D4A9";
static const char phoenixVariablesGuid[] = "112BF272ABCEE242958A0DA1622D94E3";

static std::string phoenixRange(const char* guid, const UINT32 address, const UINT32 size)
{
    std::string entry = bytesOfHex(guid);
    entry.resize(24, '\0');
    put(entry, 16, address, 4);
    put(entry, 20, size, 4);
    return entry;
}

// Sections that unpack from EFI 1.1 compression: a UI section with the name "Packed" and a raw section
static const char packedPhoenixSections[] =
    "3C0000005200000000345255B645635D7BE12127E627A7A77C66621A686D15A170EB7007"
    "F620007F069C0C82E5127CDC35EDFAA5E5AB6135D38BD4AF2A336E71B2FFD000";

// The last 128 KB of a flash with older Phoenix firmware: data with an option ROM, then a range with files, which
// follow each other without alignment, as their sections do
static std::string phoenixFlash(const std::string & ranges)
{
    std::string directory("\x01\0\x08\0\0\0\0\0", 8);
    put(directory, 4, 8 + ranges.size(), 4);
    const std::string code = phoenixName("0000000021");
    std::string files = phoenixFile(phoenixName("volumedir.bin2"), EFI_FV_FILETYPE_RAW, directory + ranges, 0x42);
    files += phoenixFile(std::string(16, '\x21'), EFI_FV_FILETYPE_PEIM,
                         ffsSection(EFI_SECTION_USER_INTERFACE, std::string("P\0e\0i\0m\0\0\0", 10))
                             + ffsSection(0xD1, "ab")
                             + ffsSection(0xC4, code + std::string("\x10\x03\xFF\xFF\x03\0", 6)));
    files += std::string(5, '\xFF');
    files += phoenixFile(std::string(16, '\x22'), EFI_FV_FILETYPE_DRIVER,
                         ffsSection(0xC6, "abcd")
                             + ffsSection(EFI_SECTION_COMPRESSION, bytesOfHex(packedPhoenixSections)));
    files += phoenixFile(
        std::string(16, '\x23'), EFI_FV_FILETYPE_FREEFORM,
        ffsSection(EFI_SECTION_COMPRESSION, bytesOfHex(packedPhoenixSections) + std::string(0x21, '\0'))
            + std::string(pe32Section(0x10000, 0, 0)).replace(3, 1, "\x1A"));
    files += phoenixFile(code, 0xC3, std::string(0x101, '\x90'), 0x40);
    files += std::string(0x100, '\xFF');
    files += phoenixFile(std::string(16, '\xFF'), EFI_FV_FILETYPE_PAD,
                         std::string(0x10000 - 0x18 - files.size(), '\xFF'));
    std::string flash(0x10000, '\xFF');
    flash.replace(0x2000, 0x400, optionRom(3));
    return flash + files;
}

static const std::string phoenixRanges =
    phoenixRange(phoenixDataGuid, 0xFFFE0000, 0x10000) + phoenixRange(phoenixFilesGuid, 0xFFFF0000, 0x10000);

TEST_CASE("A message says how much it matters")
{
    std::vector<std::string> files;
    files.push_back(ffsFile(0x11, EFI_FV_FILETYPE_FREEFORM, ffsSection(0x30, "unknown")));
    files.push_back(ffsFile(0x12, EFI_FV_FILETYPE_RAW, "data"));
    files.back()[0x10] = (char)(files.back()[0x10] ^ 0x55); // The header checksum
    TreeModel model;
    FfsParser parser(&model);
    parser.setBruteForce(true);
    REQUIRE(parser.parse(toBytes(ffsVolume(files, 0x2000))) == U_SUCCESS);
    CHECK(messageLevel(parser, "brute-force search found") == MessageLevels::Info);
    CHECK(messageLevel(parser, "section with unknown type 30h") == MessageLevels::Warning);
    CHECK(messageLevel(parser, "invalid header checksum") == MessageLevels::Error);
    CHECK(str(messageLevelToUString(MessageLevels::Info)) == "info");
    CHECK(str(messageLevelToUString(MessageLevels::Warning)) == "warning");
    CHECK(str(messageLevelToUString(MessageLevels::Error)) == "error");
}

TEST_CASE("Files of older Phoenix firmware are found by the directory of the flash")
{
    const std::string behind[] = { "", std::string(0x252, '\x11') };
    for (int i = 0; i < 2; i++) {
        CAPTURE(i);
        const UByteArray image = toBytes(phoenixFlash(phoenixRanges) + behind[i]);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK(countItems(model, Types::OptionRom) == 1);
        REQUIRE(countItems(model, Types::Volume) == 1);
        const UModelIndex volume = firstItem(model, Types::Volume);
        CHECK(model.subtype(volume) == Subtypes::PhoenixVolume);
        CHECK(str(model.name(volume)) == "FED91FBA-D37B-4EEA-8729-2EF29FB37A78");
        CHECK(str(model.info(volume)).find("Address: FFFF0000h") != std::string::npos);
        CHECK(model.base(volume) == 0x10000);
        CHECK(model.fullSize(volume) == 0x10000);

        struct Expected {
            UINT8 type;
            const char* name;
            const char* text;
            UINT32 offset;
            UINT32 size;
        };
        const UINT32 pe32 = (UINT32)pe32Section(0x10000, 0, 0).size();
        const Expected expected[] = {
            { EFI_FV_FILETYPE_RAW, "volumedir.bin2", "", 0, 0x50 },
            { EFI_FV_FILETYPE_PEIM, "21212121-2121-2121-2121-212121212121", "Peim", 0x50, 0x46 },
            { EFI_FV_FILETYPE_DRIVER, "22222222-2222-2222-2222-222222222222", "Packed", 0x9B, 0x68 },
            { EFI_FV_FILETYPE_FREEFORM, "23232323-2323-2323-2323-232323232323", "Packed", 0x103, pe32 + 0x81 },
            { 0xC3, "0000000021", "", pe32 + 0x184, 0x119 },
            { EFI_FV_FILETYPE_PAD, "Padding file", "", pe32 + 0x39D, 0xFC63 - pe32 },
        };
        std::vector<UModelIndex> files;
        for (int row = 0; row < model.rowCount(volume); row++)
            if (model.type(model.index(row, 0, volume)) == Types::File)
                files.push_back(model.index(row, 0, volume));
        REQUIRE(files.size() == 6);
        for (size_t j = 0; j < 6; j++) {
            CAPTURE(j);
            CHECK(model.subtype(files[j]) == expected[j].type);
            CHECK(str(model.name(files[j])) == expected[j].name);
            CHECK(str(model.text(files[j])) == expected[j].text);
            CHECK(model.offset(files[j]) == expected[j].offset);
            CHECK(model.fullSize(files[j]) == expected[j].size);
            CHECK(str(model.info(files[j])).find(", invalid") == std::string::npos);
        }
        FILE_RECORD fileRecord;
        REQUIRE(model.record(files[1], fileRecord));
        CHECK(str(guidToUString(fileRecord.guid, false)) == expected[1].name);

        // A code reference names the file its code is in, and no section has to start at a multiple of 4
        REQUIRE(model.rowCount(files[1]) == 3);
        const UModelIndex reference = model.index(2, 0, files[1]);
        CHECK(model.offset(reference) == 0x2C);
        CHECK(str(model.name(reference)) == "Phoenix code reference section");
        CHECK(str(model.info(reference)).find("Code file: 0000000021\nCode address: FFFF0310h\n")
              != std::string::npos);

        // The size of the unpacked data is in the stream, and no other fields are in front of that
        REQUIRE(model.rowCount(files[2]) == 2);
        const UModelIndex packed = model.index(1, 0, files[2]);
        CHECK(model.headerSize(packed) == 4);
        CHECK(str(model.info(packed)).find("Compression algorithm: EFI 1.1") != std::string::npos);
        CHECK(str(model.info(packed)).find("Decompressed size: 52h (82)") != std::string::npos);
        REQUIRE(model.rowCount(packed) == 2);
        CHECK(model.subtype(model.index(1, 0, packed)) == EFI_SECTION_RAW);

        // A section can be larger than its stream, and one more type holds images
        REQUIRE(model.rowCount(files[3]) == 2);
        const UModelIndex roomy = model.index(0, 0, files[3]);
        CHECK(model.bodySize(roomy) == 0x44);
        CHECK(model.tailSize(roomy) == 0x21);
        CHECK(model.rowCount(roomy) == 2);
        CHECK(str(model.name(model.index(1, 0, files[3]))) == "Phoenix PE32 image section");
        CHECK(str(model.info(model.index(1, 0, files[3]))).find("Image base: 10000h") != std::string::npos);

        // Names of modules are kept by the GUID of their file, which isn't where an FFS file has it
        const GuidDatabase names = guidDatabaseFromTreeRecursive(&model, model.index(0, 0));
        EFI_GUID guid;
        memset(&guid, 0x23, sizeof(guid));
        REQUIRE(names.count(guid) == 1);
        CHECK(str(names.find(guid)->second) == "Packed");
        CHECK(messageCount(parser, "") == 0);
    }
}

// Makes the byte at the given place bring the sum of all bytes to 0
static void putChecksum8(std::string & data, const size_t offset)
{
    UINT8 sum = 0;
    for (size_t i = 0; i < data.size(); i++)
        sum = (UINT8)(sum + (UINT8)data[i]);
    data[offset] = (char)(UINT8)((UINT8)data[offset] - sum);
}

// A variable of older Phoenix firmware: its name, attributes and data, of the first vendor GUID in the store
static std::string phoenixVariable(const std::string & name, const UINT32 attributes, const std::string & data)
{
    std::string variable(10, '\0');
    for (size_t i = 0; i <= name.size(); i++) {
        variable += i < name.size() ? name[i] : '\0';
        variable += '\0';
    }
    variable[2] = 1;
    variable[3] = (char)variable.size();
    variable[4] = 1;
    put(variable, 5, attributes, 4);
    variable += data;
    put(variable, 0, variable.size(), 2);
    putChecksum8(variable, 9);
    return variable;
}

TEST_CASE("The directory, variables and blocks of older Phoenix firmware are tables")
{
    std::string blocks("NAPI\x17\0\0ESCD\x17\0\x0E\0PCID\x25\0\x03\0", 0x17);
    putChecksum8(blocks, 6);
    blocks += "block of ESCD.abc";
    blocks.resize(0x1000, '\0');
    putChecksum8(blocks, 0xFFF);
    std::string store = std::string("\x12\0", 2) + std::string(16, '\x31') + std::string("\x02\0", 2);
    store += phoenixVariable("Lang", 7, "eng") + phoenixVariable("Timeout", 3, std::string("\x05\0", 2));
    const size_t variablesEnd = store.size();
    store.resize(0x1000, '\0');
    putChecksum8(store, variablesEnd);

    std::string flash = phoenixFlash(phoenixRange(phoenixDataGuid, 0xFFFE0000, 0xD000)
                                     + phoenixRange(phoenixBlocksGuid, 0xFFFED000, 0x1000)
                                     + phoenixRange(phoenixDefaultsGuid, 0xFFFEE000, 0x1000)
                                     + phoenixRange(phoenixVariablesGuid, 0xFFFEF000, 0x1000)
                                     + phoenixRange(phoenixFilesGuid, 0xFFFF0000, 0x10000));
    flash.replace(0xD000, 0x1000, blocks);
    flash.replace(0xE000, 0x1000, store);
    for (int damaged = 0; damaged < 2; damaged++) {
        CAPTURE(damaged);
        if (damaged) {
            flash[0xE000 + variablesEnd - 1] = '\x11'; // The last byte of the last variable
            flash[0xD800] = '\x11';                    // Behind the last block
        }
        const UByteArray image = toBytes(flash);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK(messageCount(parser, "") == 0);

        // The range of variables that is still blank stays blank
        CHECK(countItems(model, Types::DirectoryTable) == 3);
        std::vector<UModelIndex> tables;
        const std::vector<UModelIndex> items = childrenOf(model, model.index(0, 0));
        for (size_t i = 0; i < items.size(); i++)
            if (model.type(items[i]) == Types::DirectoryTable)
                tables.push_back(items[i]);
        tables.push_back(firstItem(model, Types::DirectoryTable, firstItem(model, Types::Volume)));
        REQUIRE(tables.size() == 3);
        CHECK(str(model.name(tables[0])) == "Phoenix block directory");
        CHECK(model.base(tables[0]) == 0xD000);
        CHECK(model.headerSize(tables[0]) == 0x17);
        CHECK(model.fullSize(tables[0]) == 0x1000);
        // Its blocks are only named, and its last byte is the checksum of the whole range
        CHECK(model.rowCount(tables[0]) == 0);
        const std::string blocksInfo = str(model.info(tables[0]));
        CHECK(blocksInfo.find("Blocks: ESCD, PCID\nDirectory checksum: ") != std::string::npos);
        CHECK(blocksInfo.find("h, valid\nChecksum: ") != std::string::npos);
        CHECK((blocksInfo.find("h, invalid, should be ") != std::string::npos) == (damaged == 1));

        CHECK(str(model.name(tables[1])) == "Phoenix variable store");
        CHECK(model.base(tables[1]) == 0xE000);
        CHECK(model.headerSize(tables[1]) == 0x14);
        CHECK(model.fullSize(tables[1]) == 0x1000);
        CHECK(str(model.info(tables[1])).find("Address: FFFEE000h\nVendor GUIDs: 1\nVariables: 2\nChecksum: ")
              != std::string::npos);
        CHECK(str(model.info(tables[1])).find(damaged ? "Checksum: invalid" : "Checksum: valid")
              != std::string::npos);
        REQUIRE(model.rowCount(tables[1]) == 3);
        const UModelIndex lang = model.index(0, 0, tables[1]);
        CHECK(str(model.name(lang)) == "Lang");
        CHECK(model.body(lang) == toBytes("eng"));
        CHECK(str(model.info(lang))
                  .find("Vendor GUID: 31313131-3131-3131-3131-313131313131\n"
                        "Attributes: 00000007h (")
              != std::string::npos);
        CHECK(str(model.info(lang)).find("h, valid") != std::string::npos);
        const UModelIndex timeout = model.index(1, 0, tables[1]);
        CHECK(str(model.name(timeout)) == "Timeout");
        CHECK(model.bodySize(timeout) == 2);
        CHECK((str(model.info(timeout)).find(", invalid, should be ") != std::string::npos) == (damaged == 1));

        CHECK(str(model.name(tables[2])) == "Phoenix flash directory");
        CHECK(model.base(tables[2]) == 0x10018);
        CHECK(model.headerSize(tables[2]) == 8);
        REQUIRE(model.rowCount(tables[2]) == 5);
        const UModelIndex range = model.index(4, 0, tables[2]);
        CHECK(str(model.name(range)) == "FED91FBA-D37B-4EEA-8729-2EF29FB37A78");
        CHECK(str(model.info(range)).find("Address: FFFF0000h\nSize: 10000h (65536)") != std::string::npos);
    }

    // A store whose variables don't fit, or a directory whose blocks don't, is data
    flash = flash.replace(0xE014, 1, "\xFF").replace(0xD00D, 1, "\xFF");
    putChecksum8(flash, 0xD006);
    const UByteArray image = toBytes(flash);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    CHECK(countItems(model, Types::DirectoryTable) == 1);
}

TEST_CASE("A directory of older Phoenix firmware that doesn't match the flash is data")
{
    const std::string flash = phoenixFlash(phoenixRanges);
    const std::string shortRanges =
        phoenixRange(phoenixDataGuid, 0xFFFE0000, 0x10000) + phoenixRange(phoenixFilesGuid, 0xFFFF0000, 0xF000);
    const std::string gapRanges =
        phoenixRange(phoenixDataGuid, 0xFFFE0000, 0xF000) + phoenixRange(phoenixFilesGuid, 0xFFFF0000, 0x10000);
    const std::string images[] = {
        std::string(flash).replace(0x10002, 1, "\x55"), // The checksum of the directory's header
        std::string(flash).replace(0x10003, 1, "\x55"), // The checksum of its data
        std::string(flash).replace(0x10054, 1, "\x55"), // The size of the next file
        std::string(flash).replace(0x103F0, 1, "\x55"), // Data between the files
        phoenixFlash(shortRanges),
        phoenixFlash(gapRanges),
        std::string(0x1000, '\xFF') + flash, // The flash doesn't end at a multiple of 64 KB
        flash.substr(0, 0x11000)             // Nor is it cut
    };
    for (size_t i = 0; i < sizeof(images) / sizeof(images[0]); i++) {
        CAPTURE(i);
        const UByteArray image = toBytes(images[i]);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK(countItems(model, Types::Volume) == 0);
        CHECK(countItems(model, Types::OptionRom) == 1);
    }
}

TEST_CASE("A legacy option ROM in a raw area is an item named by its device")
{
    for (int i = 0; i < 5; i++) {
        CAPTURE(i);
        std::string rom = optionRom(i == 1 ? 2 : 3);
        if (i == 2) // A wrong sum
            rom[0x200] = '\x12';
        if (i == 3) // The two sizes differ
            put(rom, 0x50, 3, 2);
        if (i == 4) // No PCI data structure
            rom[0x40] = 'x';
        const UByteArray image = imageWithControllerFirmware(std::string(0x13, '\x22') + rom + "data");
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        REQUIRE(countItems(model, Types::OptionRom) == (i < 2 ? 1 : 0));
        if (i >= 2)
            continue;
        const UModelIndex index = firstItem(model, Types::OptionRom);
        CHECK(model.name(index) == UString(i == 0 ? "Video BIOS" : "Option ROM"));
        CHECK(model.text(index) == UString("8086:0102"));
        CHECK(model.base(index) == 0x13);
        CHECK(model.fullSize(index) == 0x400);
        CHECK(str(model.info(index)).find("PCI data structure offset: 40h\nVendor ID: 8086h\nDevice ID: 0102h\n")
              != std::string::npos);
    }
}

// Intel's video BIOS table: a header with the platform's name, and the data with the text of the build
static std::string videoBiosTable()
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

TEST_CASE("A video BIOS table in a raw area is an item named by its platform")
{
    for (int i = 0; i < 7; i++) {
        CAPTURE(i);
        std::string table = videoBiosTable();
        if (i == 1) // The sum is only shown, as the firmware doesn't need it to be right
            table[0xF0] = '\x12';
        if (i == 2) // No build in the data
            table.replace(table.find("Build Number"), 5, "BUILD");
        if (i == 3) // The data doesn't start with its signature
            table[0x30] = 'b';
        if (i == 4) // The data ends behind the table
            put(table, 0x44, 0x101, 2);
        if (i == 5) // The table ends behind the image
            put(table, 0x18, 0x3000, 2);
        if (i == 6) // The name doesn't start with text
            table[5] = '\x01';
        const UByteArray image = imageWithControllerFirmware(std::string(0x13, '\x22') + table + "data");
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK(messageCount(parser, "") == 0);
        REQUIRE(countItems(model, Types::VideoBiosTable) == (i < 3 ? 1 : 0));
        if (i >= 3)
            continue;
        const UModelIndex index = firstItem(model, Types::VideoBiosTable);
        CHECK(str(model.name(index)) == "Video BIOS table");
        CHECK(str(model.text(index)) == "CANTIGA");
        CHECK(model.base(index) == 0x13);
        CHECK(model.headerSize(index) == 0x30);
        CHECK(model.bodySize(index) == 0x100);
        const std::string info = str(model.info(index));
        CHECK(info.find("Platform: CANTIGA\nVersion: 1.00\nData version: 142\n") != std::string::npos);
        CHECK((info.find("\nBuild: 1654 PC 14.34  06/12/2008\n") != std::string::npos) == (i != 2));
        CHECK((info.find("h, valid") != std::string::npos) == (i != 1 && i != 2));
    }
}

TEST_CASE("A video BIOS table behind a header with its name is an item of the whole block")
{
    // The block is 1000h bytes long, and the checksum of the table makes all of it add up to 0
    for (int i = 0; i < 4; i++) {
        CAPTURE(i);
        std::string block = std::string("\xF0\xF6\x50\x97\xF1\x00\x03\xFF\x03\x02\0\0\0\0\0\0VBT", 19)
            + std::string(13, '\0')
            + videoBiosTable();
        block.resize(0x1000, '\0');
        block[0x800] = '\x12';
        putChecksum8(block, 0x3A);
        if (i == 1) // The sum is only shown here too
            block[0x801] = '\x12';
        if (i == 2) // The header is of something else
            block[0x10] = 'W';
        if (i == 3) // The table ends behind the block
            put(block, 0x38, 0xFE1, 2);
        const UByteArray image = imageWithControllerFirmware(std::string(0x13, '\x22') + block + "data");
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        REQUIRE(countItems(model, Types::VideoBiosTable) == 1);
        const UModelIndex index = firstItem(model, Types::VideoBiosTable);
        CHECK(str(model.text(index)) == "CANTIGA");
        CHECK(model.base(index) == (i < 2 ? 0x13 : 0x33));
        CHECK(model.headerSize(index) == (i < 2 ? 0x50 : 0x30));
        CHECK(model.fullSize(index) == (i < 2 ? 0x1000 : i == 2 ? 0x130 : 0xFE1));
        CHECK((str(model.info(index)).find("h, valid") != std::string::npos) == (i == 0));
    }
}

TEST_CASE("The info of a video BIOS tells where its table is")
{
    const std::string table = videoBiosTable();
    for (int i = 0; i < 2; i++) {
        CAPTURE(i);
        std::string rom = optionRom(3);
        rom.replace(0x100, table.size(), table);
        if (i == 1) // Data that only starts like a table isn't one
            rom[0x130] = 'b';
        putChecksum8(rom, rom.size() - 1);
        const UByteArray image = imageWithControllerFirmware(rom);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const UModelIndex index = firstItem(model, Types::OptionRom);
        REQUIRE(index.isValid());
        CHECK(model.rowCount(index) == 0);
        CHECK(countItems(model, Types::VideoBiosTable) == 0);
        CHECK((str(model.info(index)).find("\nVideo BIOS table: CANTIGA, at offset 100h\n") != std::string::npos)
              == (i == 0));
    }
}

// A JPEG picture of 300 x 200 with stuffed bytes and a restart marker in its coded data
static std::string jpegPicture()
{
    return std::string("\xFF\xD8\xFF\xE0\x00\x10JFIF\0\x01\x01\0\0\x01\0\x01\0\0", 20)
        + std::string("\xFF\xC0\x00\x0B\x08\x00\xC8\x01\x2C\x01\x01\x11\0", 13)
        + std::string("\xFF\xDA\x00\x08\x01\x01\0\0\x3F\0", 10)
        + std::string("code\xFF\0code\xFF\xD0"
                      "code\xFF\xD9",
                      18);
}

// An NVAR entry of the GUID with index 0, a name and data, which leads to the entry at the offset next from it
static std::string nvarLink(const std::string & name, const UINT32 next, const UINT8 attributes)
{
    std::string entry("NVAR\0\0\0\0\0\0", 10);
    if (!(attributes & NVRAM_NVAR_ENTRY_DATA_ONLY))
        entry += std::string(1, '\0') + name + std::string(1, '\0');
    entry += "data";
    put(entry, 4, entry.size(), 2);
    put(entry, 6, next, 3);
    put(entry, 9, attributes, 1);
    return entry;
}

TEST_CASE("The brute-force search finds files and NVAR stores around data the normal parse takes first")
{
    const std::string picture = jpegPicture();
    const std::string file = ffsFile(0x41, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, picture));
    std::string block(0x200, '\xFF');
    block.replace(0, 22, std::string("\xAA\x55VPD\0RESERVEN24ET59W ", 22));
    const UINT8 named = NVRAM_NVAR_ENTRY_ASCII_NAME | NVRAM_NVAR_ENTRY_VALID;
    const std::string link = nvarLink("Link", 0x300, named) + nvarLink("Full", 0xFFFFFF, named);
    const std::string store = link
        + std::string(0x80 - link.size(), '\xFF')
        + block
        + std::string(0x80, '\xFF')
        + nvarLink("", 0xFFFFFF, NVRAM_NVAR_ENTRY_DATA_ONLY | NVRAM_NVAR_ENTRY_VALID);
    const struct {
        std::string area;
        UINT8 dataType;  // What the normal parse finds
        UINT8 foundType; // What lies around it
        int foundCount;
    } cases[] = {
        { "junk" + file + "junk", Types::Picture, Types::File, 1 },
        // The entry the link leads to has no name, and one alone counts only with a name
        { store + "junk", Types::VendorData, Types::NvarEntry, 2 },
        // These end in front of the data, so the normal items stay as they are
        { ffsFile(0x41, EFI_FV_FILETYPE_RAW, "body") + picture + "junk", Types::Picture, Types::File, 1 },
        { nvarLink("Link", 0x14, named) + nvarLink("Full", 0xFFFFFF, named) + block, Types::VendorData,
          Types::NvarEntry, 2 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = imageWithControllerFirmware(cases[i].area);
        TreeModel normal;
        FfsParser normalParser(&normal);
        REQUIRE(normalParser.parse(image) == U_SUCCESS);
        REQUIRE(countItems(normal, cases[i].dataType) == 1);
        REQUIRE(countItems(normal, cases[i].foundType) == 0);

        TreeModel model;
        FfsParser parser(&model);
        parser.setBruteForce(true);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK(countItems(model, cases[i].foundType) == cases[i].foundCount);
        const bool cut = i < 2;
        const UModelIndex data = firstItem(model, cases[i].dataType);
        CHECK(model.offset(data) == normal.offset(firstItem(normal, cases[i].dataType)));
        CHECK((model.action(data) == Actions::Remove) == cut);
        CHECK(countItems(model, cases[i].dataType) == (cut ? 2 : 1));
        CHECK(countItems(model, Types::Volume) == 1);
    }
}

TEST_CASE("A JPEG picture in a raw area is an item that ends with its last marker")
{
    const std::string picture = jpegPicture();
    const std::string cut = picture.substr(0, picture.size() - 2);
    const struct {
        std::string area;
        UINT32 base; // of the picture
    } cases[] = { { "data" + picture + "data", 4 },
                  { cut + picture, (UINT32)cut.size() }, // The first one has no end
                  { cut + std::string(0x10, '\0') + std::string("\xFF\xF0"), 0 },
                  { std::string("\xFF\xD8\xFF\xE0\x00\x02\xFF\xD9", 8), 0 } }; // Nothing in it
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = imageWithControllerFirmware(cases[i].area);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        REQUIRE(countItems(model, Types::Picture) == (i < 2 ? 1 : 0));
        if (i >= 2)
            continue;
        const UModelIndex index = firstItem(model, Types::Picture);
        CHECK(model.subtype(index) == Subtypes::JpegPicture);
        CHECK(model.name(index) == UString("JPEG picture"));
        CHECK(model.text(index) == UString("300 x 200"));
        CHECK(model.base(index) == cases[i].base);
        CHECK(model.fullSize(index) == picture.size());
        CHECK(str(model.info(index)).find("Dimensions: 300 x 200\n") != std::string::npos);
    }
}

TEST_CASE("A JPEG picture that ends right behind a short segment is found and described alike")
{
    const std::string picture = jpegPicture().substr(0, 33) + std::string("\xFF\xDA\x00\x02x\xFF\xD9", 7);
    const UByteArray image = imageWithControllerFirmware("data" + picture + "data");
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    REQUIRE(countItems(model, Types::Picture) == 1);
    CHECK(model.fullSize(firstItem(model, Types::Picture)) == picture.size());
    CHECK(model.name(firstItem(model, Types::Picture)) == UString("JPEG picture"));
}

TEST_CASE("A BMP picture in a raw area is an item when its size is that of its pixels")
{
    for (int i = 0; i < 4; i++) {
        CAPTURE(i);
        // 17 pixels of 4 bits are 9 bytes, which a row of 12 bytes holds
        std::string picture("BM\0\0\0\0\0\0\0\0\x76\0\0\0\x28\0\0\0\x11\0\0\0\x05\0\0\0\x01\0\x04\0", 30);
        picture.resize(0x76 + 5 * 12, '\0');
        put(picture, 2, (UINT32)picture.size(), 4);
        if (i == 1) // Rows from the top to the bottom
            put(picture, 22, (UINT32)-5, 4);
        if (i == 2) // More rows than there is data
            picture[22] = 6;
        if (i == 3) // A compression that doesn't tell the size
            picture[30] = 2;
        const UByteArray image = imageWithControllerFirmware("data" + picture + "data");
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        REQUIRE(countItems(model, Types::Picture) == (i < 2 ? 1 : 0));
        if (i >= 2)
            continue;
        const UModelIndex index = firstItem(model, Types::Picture);
        CHECK(model.subtype(index) == Subtypes::BmpPicture);
        CHECK(model.name(index) == UString("BMP picture"));
        CHECK(model.text(index) == UString("17 x 5"));
        CHECK(model.fullSize(index) == picture.size());
        CHECK(str(model.info(index)).find("Dimensions: 17 x 5\nBits per pixel: 4\n") != std::string::npos);
    }
}

// A volume with the block right behind its free space, and nothing but erased bytes behind the block
static UByteArray volumeEndingWith(const std::string & block, const UINT32 blankSize)
{
    std::string volume = ffsVolume(std::vector<std::string>(), 0x2000);
    volume.replace(volume.size() - block.size() - blankSize, block.size(), block);
    return toBytes(volume);
}

static bool unknownVolumeData(const FfsParser & parser)
{
    return hasMessage(parser, "non-UEFI data found in volume free space");
}

TEST_CASE("Insyde's blocks at the end of a volume are items of the volume")
{
    const std::string random = std::string(0x80, '\xA5') + std::string(0x80, '\x5A');
    const std::string hs2 = std::string("$HS2")
        + std::string(12, '\0')
        + std::string("\xEE\x8C\xF1\x9E\xF2\xD6\x56\x41\xB6\xC6\xEE\x98\x92\x76\x83\xC8", 16)
        + random;
    const std::string hcs = std::string("$HCS\x35\xA2\x29\xB2", 8) + std::string(8, '\0');
    const std::string hss = std::string("$HSS") + std::string(28, '\0') + random;
    const UByteArray image = volumeEndingWith(hs2 + hcs + hss, 0);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK_FALSE(unknownVolumeData(parser));
    CHECK(ParserInvariants(&model).verify(image).empty());
    CHECK(countItems(model, Types::Padding) == 0);
    REQUIRE(countItems(model, Types::VendorData) == 3);
    const UModelIndex first = firstItem(model, Types::VendorData);
    const UModelIndex volume = model.parent(first);
    REQUIRE(model.type(volume) == Types::Volume);
    const struct {
        const char* name;
        UINT32 size;
    } expected[] = { { "Insyde $HS2 block", 0x120 },
                     { "Insyde $HCS block", 0x10 },
                     { "Insyde $HSS block", 0x120 } };
    for (int i = 0; i < 3; i++) {
        CAPTURE(i);
        const UModelIndex index = model.index(model.rowCount(volume) - 3 + i, 0, volume);
        CHECK(model.subtype(index) == Subtypes::InsydeVendorData);
        CHECK(model.name(index) == UString(expected[i].name));
        CHECK(model.fullSize(index) == expected[i].size);
    }
    CHECK(str(model.info(first)).find("GUID: 9EF18CEE-D6F2-4156-B6C6-EE98927683C8\n") != std::string::npos);
}

TEST_CASE("HP's block at the end of a volume shows the board and the version")
{
    for (int i = 0; i < 2; i++) {
        CAPTURE(i);
        const std::string block = std::string("$SIG0F.0A68PVI") + std::string(14, '\0') + std::string(4, '\xFF');
        // Some volumes have a signature in front of it
        const UByteArray image = volumeEndingWith(std::string(i == 0 ? 0 : 0x100, '\xA5') + block, 0);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK_FALSE(unknownVolumeData(parser));
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK(countItems(model, Types::Padding) == i);
        REQUIRE(countItems(model, Types::VendorData) == 1);
        const UModelIndex index = firstItem(model, Types::VendorData);
        CHECK(model.type(model.parent(index)) == Types::Volume);
        CHECK(model.subtype(index) == Subtypes::HpVendorData);
        CHECK(model.name(index) == UString("HP version block"));
        CHECK(model.text(index) == UString("0F.0A"));
        CHECK(model.fullSize(index) == 0x20);
        CHECK(str(model.info(index)).find("Version: 0F.0A\nBoard ID: 68PVI\n") != std::string::npos);
    }
}

// A record of HP's flash log: a start byte, the size of the whole record, a type, data and an end byte
static std::string hpFlashLogRecord(const UINT16 type, const std::string & data = std::string())
{
    std::string record("\xAA\0\0\0", 4);
    record += data + "\xEE";
    put(record, 1, record.size(), 1);
    put(record, 2, type, 2);
    return record;
}

TEST_CASE("HP's flash log is one item that lists the updates it tells the end of")
{
    const std::string header("$FLSHLOG\x01\0\0\x0F\xFF\xFF\xFF\xFF", 16);
    // The first update has no end, the last one names no file. Times are BCD
    const std::string records = hpFlashLogRecord(0x1000, std::string("\x20\x24\x06\x04\x21\x51\x50", 7))
        + hpFlashLogRecord(0x1084, std::string("08A3C.BIN\0", 10))
        + hpFlashLogRecord(0x1085, std::string("F.17 -> F.18\0", 13))
        + hpFlashLogRecord(0x1011)
        + hpFlashLogRecord(0x1084, std::string("08A3D.BIN\0", 10))
        + hpFlashLogRecord(0x1085, std::string("F.18 -> F.22\0", 13))
        + hpFlashLogRecord(0x1001, std::string("\x20\x24\x12\x07\x13\x03\x15", 7))
        + hpFlashLogRecord(0x1180, std::string("08924F06 -> 08924F30\0", 21))
        + hpFlashLogRecord(0x1001, std::string("\x20\x24\x13\x07\x13\x03\x15", 7))
        + hpFlashLogRecord(0x1001, std::string("\x20\x25\x01\x31\x00\x00\x59", 7));
    const std::string cut = records.substr(0, records.size() - 1);
    const struct {
        std::string log;
        size_t size; // Of the item, or 0 if there is none
        const char* info;
    } cases[] = {
        { header + records, header.size() + records.size(),
          "Records: 10\nUpdates: 3\nUpdate: 07.12.2024 13:03:15, 08A3D.BIN, F.18 -> F.22\n"
          "Update: invalid date, 08924F06 -> 08924F30\nUpdate: 31.01.2025 00:00:59\n" },
        { header + cut, header.size() + records.size() - 12, "Records: 9\nUpdates: 2\n" },
        { header + hpFlashLogRecord(0x1011), header.size() + 5, "Records: 1\nUpdates: 0\n" },
        { header, 0, "" },
        { std::string("$FLSHLOGH93u\x06\x80\x7B\x08", 16) + records, 0, "" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        const UByteArray image = toBytes(ffsVolume(std::vector<std::string>())
                                         + std::string(0x20, '\x11')
                                         + cases[i].log
                                         + std::string(0x40, '\xFF'));
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const UModelIndex item = firstItem(model, Types::VendorData);
        REQUIRE(item.isValid() == (cases[i].size != 0));
        if (!item.isValid())
            continue;
        CHECK(model.subtype(item) == Subtypes::HpVendorData);
        CHECK(model.name(item) == UString("HP flash log"));
        CHECK(model.text(item).isEmpty());
        CHECK(model.fullSize(item) == cases[i].size);
        CHECK(model.headerSize(item) == header.size());
        CHECK(model.rowCount(item) == 0);
        CHECK(str(model.info(item)).find(cases[i].info) != std::string::npos);
    }
}

TEST_CASE("Sony's picture data at the end of a volume has a checksum")
{
    for (int i = 0; i < 2; i++) {
        CAPTURE(i);
        std::string block = std::string("$AI0\x40\0\0\0\x1A\0\x01\0\0\0\0\0", 16)
            + std::string("\x28\0\0\0\xD8\x5C\x9B\0", 8)
            + std::string(0x28, '\x77');
        UINT8 sum = 0;
        for (size_t k = 0; k < block.size(); k++)
            sum = (UINT8)(sum + (UINT8)block[k]);
        block[15] = (char)(0U - sum - (UINT8)i);
        const UByteArray image = volumeEndingWith(block, 0x100);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK_FALSE(unknownVolumeData(parser));
        CHECK(ParserInvariants(&model).verify(image).empty());
        REQUIRE(countItems(model, Types::VendorData) == 1);
        const UModelIndex index = firstItem(model, Types::VendorData);
        CHECK(model.subtype(index) == Subtypes::SonyVendorData);
        CHECK(model.name(index) == UString("Sony picture data"));
        CHECK(model.fullSize(index) == 0x40);
        const std::string info = str(model.info(index));
        CHECK(info.find("Uncompressed size: 9B5CD8h (10181848)\n") != std::string::npos);
        CHECK((info.find(", valid\n") != std::string::npos) == (i == 0));
        CHECK(hasMessage(parser, "Sony picture data checksum is invalid") == (i == 1));
    }
}

TEST_CASE("Insyde's software list shows its product and has the unpacked list in it")
{
    // "software list " eight times
    const std::string packed("\x5D\x00\x00\x80\x00\x70\x00\x00\x00\x00\x00\x00\x00\x00\x39\x9B\xC8\xF7\xBA"
                             "\xD8\xE1\xBC\xE2\x13\x95\xC4\xE8\xA3\xB1\x46\x80\x2E\xC9\x50\xFF\xFF\xFC\xA8"
                             "\xF0\x00",
                             40);
    std::string header("H2O_SBOM\0\0\x01\0", 12);
    header += std::string("\xAE\xDB\x68\xEB\xEF\x3A\x77\x50\x92\xAE\x90\x16\xD1\xF0\xC8\x56", 16);
    header += std::string("\x07Insyde\0\x05"
                          "Dell\0\x07"
                          "1.13.1\0",
                          22);
    header += std::string("\x53\x42\x4F\x4D\xD6\xBA\x2E\xAC\xA3\xE6\x7A\x52\xAA\xEE\x3B\xAF", 16);
    header += std::string("\x03\x19\0\0\0\0\0\x01\x02", 9);
    put(header, 8, header.size(), 2);
    put(header, header.size() - 6, packed.size(), 4);
    for (int i = 0; i < 4; i++) {
        CAPTURE(i);
        std::string list = header + packed;
        if (i == 1) // Damaged data
            list.replace(header.size() + 13, 8, std::string(8, '\xFF'));
        if (i == 2) // The header's size isn't that of its fields
            list[8] = (char)(header.size() + 1);
        if (i == 3) // No uSWID header behind the texts
            list[header.size() - 25] = 'x';
        const UByteArray image = imageWithControllerFirmware("data" + list + "data");
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        REQUIRE(countItems(model, Types::VendorData) == (i < 2 ? 1 : 0));
        CHECK(hasMessage(parser, "Insyde software list can't be unpacked") == (i == 1));
        if (i >= 2)
            continue;
        const UModelIndex index = firstItem(model, Types::VendorData);
        CHECK(model.subtype(index) == Subtypes::InsydeVendorData);
        CHECK(model.name(index) == UString("Insyde software list"));
        CHECK(model.text(index) == UString("1.13.1"));
        CHECK(model.header(index).size() == (int)header.size());
        CHECK(model.fullSize(index) == list.size());
        CHECK(str(model.info(index))
                  .find("Vendor: Insyde\nProduct: Dell\nVersion: 1.13.1\n"
                        "GUID: EB68DBAE-3AEF-5077-92AE-9016D1F0C856\nuSWID version: 3\n"
                        "Compression algorithm: LZMA\n")
              != std::string::npos);
        CHECK(model.uncompressedData(index).size() == (i == 0 ? 112 : 0));
        REQUIRE(model.rowCount(index) == (i == 0 ? 1 : 0));
        if (i == 0) {
            const UModelIndex child = model.index(0, 0, index);
            CHECK(model.type(child) == Types::Padding);
            CHECK(model.body(child) == model.uncompressedData(index));
            CHECK(model.body(child).left(14) == toBytes("software list "));
        }
    }
}

// A record of Dell's hash table: a running page number, the offset in the flash and the number of pages, then the
// version of the ME for one of its ranges, how much of the last page is hashed, and the hash
static std::string dellHashRecord(const UINT32 page, const UINT32 offset, const std::string & range,
                                  const bool me = false, const UINT32 lastPageSize = 0x1000)
{
    const std::string hashed = range.substr(0, range.size() - 0x1000 + lastPageSize);
    std::string record(0x18, '\xFF');
    put(record, 0, page, 4);
    put(record, 4, offset, 4);
    put(record, 8, range.size() / 0x1000, 4);
    put(record, 20, 0U - (lastPageSize << 12), 4);
    if (me)
        record.replace(12, 8, std::string("\x0F\0\0\0\x29\0\x6E\x08", 8));
    UINT8 digest[SHA256_HASH_SIZE];
    sha256(hashed.data(), (unsigned long)hashed.size(), digest);
    return record + std::string(reinterpret_cast<const char*>(digest), sizeof(digest));
}

// The table of 1000h bytes with its signature in front
static std::string dellHashTable(const std::string & records)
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

// A volume of the name Dell uses for its tables, without files and with the data given at the offsets given
static std::string dellVolume(const std::vector<std::pair<UINT32, std::string>> & blocks)
{
    std::string volume = ffsVolume(std::vector<std::string>(), 0x4000);
    for (size_t i = 0; i < blocks.size(); i++)
        volume.replace(blocks[i].first, blocks[i].second.size(), blocks[i].second);
    return volume;
}

TEST_CASE("The signature in front of Dell's tables covers the rest of them")
{
    // Made with the same test key as the ones of the PFR block
    const std::string signature = bytesOfHex(
        "8D4F576F5F4BBE836540EBD2B94C60F95BE8C231C026A4009BC832B120FF96CD8035D5CAF2F9CE39041B2938E4264D38"
        "6EFF67BBB768FD46F65ABC40ED709A6B");
    const std::string key = bytesOfHex(pfrTestKey);
    const UINT8* const testKey = reinterpret_cast<const UINT8*>(key.data());
    const std::string valid = signature + dellHashTable("").substr(DELL_SIGNATURE_SIZE);
    CHECK(isDellSignatureValid(toBytes(valid), testKey));
    CHECK_FALSE(isDellSignatureValid(toBytes(valid), dellPublicKey));
    CHECK_FALSE(isDellSignatureValid(toBytes(valid.substr(0, valid.size() - 1)), testKey));
    CHECK_FALSE(isDellSignatureValid(toBytes(signature.substr(1)), testKey));
    const size_t changed[] = { 0x00, 0x3F, 0x40, 0x103F };
    for (size_t i = 0; i < sizeof(changed) / sizeof(changed[0]); i++) {
        CAPTURE(i);
        std::string bytes = valid;
        bytes[changed[i]] ^= 1;
        CHECK_FALSE(isDellSignatureValid(toBytes(bytes), testKey));
    }
}

TEST_CASE("The ranges of Dell's hash table are checked against the image")
{
    const std::string first = ffsVolume(
        std::vector<std::string>(1, ffsFile(0x41, EFI_FV_FILETYPE_RAW, std::string(0x100, 'a'))), 0x1000);
    const std::string last = topVolume(std::vector<std::string>(), 0, 0x1000);
    const std::string other(0x1000, 'x');
    // An image of 6000h bytes is the end of a 16 MB flash
    const UINT32 start = 0x1000000 - 0x6000;
    const std::string me = dellHashRecord(2, 0x1000, other, true);
    const struct {
        std::string records;
        const char* result;
        bool message;
    } cases[] = {
        { dellHashRecord(0, start, first) + dellHashRecord(1, 0xFFF000, last) + me, "valid", false },
        { dellHashRecord(0, start, other) + dellHashRecord(1, 0xFFF000, last) + me, "invalid", true },
        // The same range at its place in a smaller flash
        { dellHashRecord(0, start, first)
              + dellHashRecord(1, start + 0x1000, first)
              + dellHashRecord(2, 0xFFF000, last),
          "valid", false },
        // Nothing tells where the image lies in the flash
        { dellHashRecord(0, start, other) + dellHashRecord(1, 0xFFF000, other),
          "not verified, no range fits the image", false },
        { me, "not verified, no range fits the image", false },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const std::vector<std::pair<UINT32, std::string>> blocks(
            1, std::make_pair(0xFC0, dellHashTable(cases[i].records)));
        const UByteArray image = toBytes(first + dellVolume(blocks) + last);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK_FALSE(unknownVolumeData(parser));
        const UModelIndex table = firstItem(model, Types::DirectoryTable);
        REQUIRE(table.isValid());
        CHECK(model.subtype(table) == Subtypes::DellHashTable);
        CHECK(model.name(table) == UString("Dell hash table"));
        CHECK(model.type(model.parent(table)) == Types::Volume);
        CHECK(model.base(table) == 0x1FC0);
        CHECK(model.header(table).size() == 0x60);
        CHECK(model.fullSize(table) == 0x1040);
        const std::string info = str(model.info(table));
        CHECK(info.find("Version: 13\n") != std::string::npos);
        CHECK(info.find(str(usprintf("Range count: %u\n", (UINT32)(cases[i].records.size() / 0x38))))
              != std::string::npos);
        // Dell's key didn't make the signature of this table
        CHECK(info.find("Signature: invalid\n") != std::string::npos);
        CHECK(hasMessage(parser, "signature of the Dell hash table is invalid"));
        CHECK((info + "\n").find(std::string("BIOS ranges: ") + cases[i].result + "\n") != std::string::npos);
        CHECK(hasMessage(parser, "Dell hash table has an invalid hash") == cases[i].message);

        // An item for each record, zeros up to the data that the header leads to, and that data
        const int count = (int)(cases[i].records.size() / 0x38);
        REQUIRE(model.rowCount(table) == count + 2);
        for (int j = 0; j < count; j++) {
            CAPTURE(j);
            const UModelIndex record = model.index(j, 0, table);
            CHECK(model.type(record) == Types::DirectoryTableEntry);
            CHECK(str(itemSubtypeToUString(model.type(record), model.subtype(record))) == "Dell flash range");
            CHECK(str(model.name(record)) == "Flash range");
            CHECK(model.offset(record) == 0x60 + (UINT32)j * 0x38);
            CHECK(model.fullSize(record) == 0x38);
            CHECK(str(model.info(record)).find("Hash: ") != std::string::npos);
        }
        CHECK(model.type(model.index(count, 0, table)) == Types::Padding);
        const UModelIndex tableData = model.index(count + 1, 0, table);
        CHECK(str(model.name(tableData)) == "Dell page ECC table");
        CHECK(str(model.info(tableData)).find(str(usprintf("Page count: %d\nEntry size: 34h (52)", count)))
              != std::string::npos);
        CHECK(model.subtype(tableData) == Subtypes::DellVendorData);
        CHECK(model.offset(tableData) == 0x610);
        CHECK(model.fullSize(tableData) == 0xA30);
        const std::string firstInfo = str(model.info(model.index(0, 0, table))) + "\n";
        const char* const results[] = { "valid", "invalid", "valid", "not verified, no range fits the image",
                                        "not verified, no range fits the image" };
        CHECK(firstInfo.find(std::string("Hash: ") + results[i] + "\n") != std::string::npos);
        const bool isMeRange = i == 4;
        CHECK((firstInfo.find("ME version: ") != std::string::npos) == isMeRange);
        if (!isMeRange)
            CHECK(firstInfo.find("Range offset: FFA000h\nRange size: 1000h (4096)\nSHA-256 hash: ")
                  != std::string::npos);
    }
}

// An entry of Dell's page ECC table for a page with a single byte that isn't zero, which has one set bit: the
// XOR of the blocks of 20h bytes, a parity bit for each of them, and the sum of the 32-bit words
static std::string dellPageEcc(const size_t offset, const UINT8 value)
{
    std::string entry(0x34, '\0');
    entry[offset % 0x20] = (char)value;
    entry[0x20 + offset / 0x20 / 8] = (char)(1 << offset / 0x20 % 8);
    entry[0x30 + offset % 4] = (char)value;
    return entry;
}

TEST_CASE("Dell's page ECC table tells which pages of a range with a wrong hash differ")
{
    std::vector<std::vector<UINT16>> regions;
    regions.push_back(region(0, 0, 0));
    regions.push_back(region(1, 1, 8));
    const std::string first = ffsVolume(std::vector<std::string>(), 0x1000);
    const std::string last = topVolume(std::vector<std::string>(), 0, 0x1000);
    std::string pages(0x2000, '\0');
    pages[0x0021] = '\x01';
    pages[0x1FFF] = '\x80';
    const std::string entries = dellPageEcc(0x21, 0x01) + dellPageEcc(0xFFF, 0x80);
    const std::string bios = dellHashRecord(1, 0x6000, pages);
    const std::string me = dellHashRecord(1, 0x6000, std::string(0x1000, 'x'), true, 0x48);
    const struct {
        std::string record;
        std::string entries;
        size_t changed[2]; // Offsets of changed bytes of the pages, or 0
        const char* info;  // The end of the info
    } cases[] = {
        { bios, entries, { 0, 0 }, "\nHash: valid\n" },
        { bios, entries, { 0x1400, 0 }, "\nHash: invalid\nPages that differ: 1 of 2, first at 7000h\n" },
        { bios, entries, { 0x1400, 0x10 }, "\nHash: invalid\nPages that differ: 2 of 2, first at 6000h\n" },
        // A range of a single page
        { me, entries, { 0x47, 0 }, "\nHash: invalid, the image has other ME data\n" },
        // Entries that were made for other data than the hash
        { dellHashRecord(1, 0x6000, std::string(0x2000, 'x')),
          entries,
          { 0, 0 },
          "\nHash: invalid\nPages that differ: 0 of 2\n" },
        // The entry of the last page ends behind the table
        { dellHashRecord(0x31, 0x6000, pages), entries, { 0x1400, 0 }, "\nHash: invalid\n" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string table = dellHashTable(dellHashRecord(0, 0x1000, first) + cases[i].record);
        const size_t entriesOffset = 0x610 + 0x34;
        table.replace(entriesOffset, cases[i].entries.size(), cases[i].entries);
        std::string changed = pages;
        for (size_t j = 0; j < 2; j++) {
            if (cases[i].changed[j] != 0)
                changed[cases[i].changed[j]] ^= 0x10;
        }
        const std::vector<std::pair<UINT32, std::string>> blocks(1, std::make_pair(0xFC0, table));
        const UByteArray image = toBytes(intelDescriptor(regions) + first + dellVolume(blocks) + changed + last);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const UModelIndex item = firstItem(model, Types::DirectoryTable);
        REQUIRE(item.isValid());
        const std::string info = str(model.info(model.index(1, 0, item)));
        const std::string end = cases[i].info;
        CHECK(info.substr(info.size() - std::min(info.size(), end.size())) == end);
        CHECK(str(parser.getSecurityInfo()).find(end) != std::string::npos);
    }
}

TEST_CASE("A signed hash table of Dell's without records has its data below it")
{
    const std::vector<std::pair<UINT32, std::string>> blocks(1, std::make_pair(0xFC0, dellHashTable("")));
    const UByteArray image = toBytes(dellVolume(blocks));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    const UModelIndex table = firstItem(model, Types::DirectoryTable);
    REQUIRE(table.isValid());
    REQUIRE(model.rowCount(table) == 2);
    CHECK(model.type(model.index(0, 0, table)) == Types::Padding);
    CHECK(model.offset(model.index(1, 0, table)) == 0x610);
}

TEST_CASE("The offsets of Dell's hash table count from the Intel descriptor")
{
    // With a descriptor the place of the image is known, so a wrong hash is one even if no other range matches
    std::vector<std::vector<UINT16>> regions;
    regions.push_back(region(0, 0, 0));
    regions.push_back(region(1, 1, 6));
    const std::string first = ffsVolume(std::vector<std::string>(), 0x1000);
    const std::string last = topVolume(std::vector<std::string>(), 0, 0x1000);
    for (int i = 0; i < 2; i++) {
        CAPTURE(i);
        const std::string records = dellHashRecord(0, 0x1000, i == 0 ? first : std::string(0x1000, 'x'));
        const std::vector<std::pair<UINT32, std::string>> blocks(1, std::make_pair(0xFC0, dellHashTable(records)));
        const UByteArray image = toBytes(intelDescriptor(regions) + first + dellVolume(blocks) + last);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex table = firstItem(model, Types::DirectoryTable);
        REQUIRE(table.isValid());
        CHECK(str(model.info(table)).find(i == 0 ? "BIOS ranges: valid" : "BIOS ranges: invalid")
              != std::string::npos);
        CHECK(hasMessage(parser, "Dell hash table has an invalid hash") == (i == 1));
    }
}

TEST_CASE("Dell's records of ME ranges tell how much of a page is hashed, and a mismatch is a warning")
{
    std::vector<std::vector<UINT16>> regions;
    regions.push_back(region(0, 0, 0));
    regions.push_back(region(1, 1, 6));
    const std::string first = ffsVolume(std::vector<std::string>(), 0x1000);
    const std::string last = topVolume(std::vector<std::string>(), 0, 0x1000);
    const std::string other(0x1000, 'x');
    const std::string descriptor = intelDescriptor(regions);
    const std::string bios = dellHashRecord(0, 0x1000, first);
    const struct {
        std::string record;
        const char* info;
        UINT32 coverage; // The size of the range that is recorded as checked, or 0
    } cases[] = {
        { dellHashRecord(1, 0x1000, first, true, 0x48),
          "Range size: 1000h (4096)\nHashed size: 48h (72)\nME version: 15.0.41.2158\nSHA-256 hash: ", 0x48 },
        { dellHashRecord(1, 0x1000, first, true),
          "Range size: 1000h (4096)\nME version: 15.0.41.2158\nSHA-256 hash: ", 0x1000 },
        { dellHashRecord(1, 0, descriptor + first, true), "Range size: 2000h (8192)\nME version: ", 0x2000 },
        { dellHashRecord(1, 0x1000, other, true, 0x48), "\nHash: invalid, the image has other ME data\n", 0 },
        { dellHashRecord(1, 0x100000, other, true), "\nHash: not verified, the image doesn't hold the range\n",
          0 },
        // Only single pages are known to be hashed in part, and a part isn't longer than a page
        { dellHashRecord(1, 0, descriptor + first, true, 0x48),
          "\nHash: not verified, the size of the hashed data isn't known\n", 0 },
        { dellHashRecord(1, 0x1000, first, true, 0x48).replace(20, 4, std::string("\xFF\xFF\xFF\xFF", 4)),
          "\nHash: not verified, the size of the hashed data isn't known\n", 0 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const std::vector<std::pair<UINT32, std::string>> blocks(
            1, std::make_pair(0xFC0, dellHashTable(bios + cases[i].record)));
        const UByteArray image = toBytes(descriptor + first + dellVolume(blocks) + last);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex table = firstItem(model, Types::DirectoryTable);
        REQUIRE(table.isValid());
        CHECK(str(model.info(table)).find("BIOS ranges: valid") != std::string::npos);
        const UModelIndex entry = model.index(1, 0, table);
        const std::string info = str(model.info(entry)) + "\n";
        CHECK(info.find(cases[i].info) != std::string::npos);
        const bool mismatch = info.find("Hash: invalid") != std::string::npos;
        int warnings = 0;
        const std::vector<Message> messages = parser.getMessages();
        for (size_t j = 0; j < messages.size(); j++) {
            if (str(messages[j].text).find("in the Dell hash table has an invalid hash") == std::string::npos)
                continue;
            warnings++;
            CHECK(messages[j].level == MessageLevels::Warning);
            CHECK(messages[j].index == entry);
            CHECK(str(messages[j].text).find("ME range at flash offset 1000h in") != std::string::npos);
        }
        CHECK(warnings == (mismatch ? 1 : 0));
        CHECK((info.find("Hash: valid\n") != std::string::npos) == (cases[i].coverage != 0));
        const std::vector<COVERAGE_RECORD> coverage = coverageOf(model, table);
        REQUIRE(coverage.size() == (cases[i].coverage != 0 ? 2 : 1));
        if (cases[i].coverage != 0)
            CHECK(coverage[1].size == cases[i].coverage);
    }
}

TEST_CASE("Dell's other tables are items of the volume they lie in")
{
    // The record table stands right behind the volume's header and holds the GUID of the volume
    std::string records(0x7E, '\0');
    put(records, 0x0C, 1, 4);
    records.replace(0x3E, 16, "\x96\x82\x21\x41\x80\xCE\xFC\x41\xBD\xF3\x00\x1C\xBD\x03\x95\xC7", 16);
    put(records, 0x5E, 0xA000F6, 4);
    put(records, 0x62, 0x60, 4);
    put(records, 0x6E, 1, 2);
    put(records, 0x72, 2, 2);
    records += std::string(0x60, '\x11');
    std::string sist("SIST\x02\0\0\0\x10\x08\0\0", 12);
    sist += std::string(0x804, '\x77');
    sist = std::string(0x40, '\xA5') + sist + std::string(0x1000 - sist.size(), '\0');
    std::string firstSist = sist;
    put(firstSist, 0x44, 1, 4);
    const std::string empty("ECCMBIST\0\0\0\0\x18\0\0\0\x20\0\0\0\xD0\x05\0\0", 24);
    std::string wrongCount = records;
    put(wrongCount, 0x72, 3, 2);

    const struct {
        std::string block;
        UINT32 offset;
        UINT8 type;
        UINT8 subtype;
        const char* name;
        const char* info;
    } cases[] = {
        { records, 0x48, Types::VendorData, Subtypes::DellVendorData, "Dell record table",
          "Volume GUID: 41218296-CE80-41FC-BDF3-001CBD0395C7\nRecord offset: A000F6h\nRecord count: 2\n" },
        { sist, 0xFC0, Types::VendorData, Subtypes::DellVendorData, "Dell SIST block",
          "Version: 2\nData size: 810h (2064)\n"
          "Signature: not verified, how version 2 is signed isn't known\n" },
        { firstSist, 0xFC0, Types::VendorData, Subtypes::DellVendorData, "Dell SIST block",
          "Version: 1\nData size: 810h (2064)\nSignature: invalid\n" },
        { empty, 0x1000, Types::DirectoryTable, Subtypes::DellHashTable, "Dell hash table",
          "Version: 0\nRange count: 0\n" },
        { wrongCount, 0x48, 0, 0, NULL, NULL },
        { sist.substr(0, sist.size() - 1) + "x", 0xFC0, 0, 0, NULL, NULL },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const std::vector<std::pair<UINT32, std::string>> blocks(1,
                                                                 std::make_pair(cases[i].offset, cases[i].block));
        const UByteArray image = toBytes(dellVolume(blocks));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK(unknownVolumeData(parser) == (cases[i].name == NULL));
        if (!cases[i].name) {
            CHECK(countItems(model, Types::VendorData) == 0);
            continue;
        }
        CHECK_FALSE(hasMessage(parser, "file header parsing failed"));
        CHECK(hasMessage(parser, "signature of the Dell SIST block is invalid") == (cases[i].block == firstSist));
        const UModelIndex index = firstItem(model, cases[i].type);
        REQUIRE(index.isValid());
        CHECK(model.subtype(index) == cases[i].subtype);
        CHECK(model.name(index) == UString(cases[i].name));
        CHECK(model.base(index) == cases[i].offset);
        CHECK(model.fullSize(index) == cases[i].block.size());
        CHECK(str(model.info(index)).find(cases[i].info) != std::string::npos);
    }
}

// HP's table of the places where the second copy of 12000h bytes differs from the first: the one at 8 by one byte,
// 248 more by two bytes, each 8 bytes on, and the one that ends the copy
static std::string hpDifferenceTable(const int steps = 248, const std::string & bytes = "\x35",
                                     const std::string & moreCodes = "", const UINT32 last = 0x11FFD)
{
    std::string table("\0\x01\0\0\0", 5);
    table[1] = (char)bytes.size();
    table += bytes + std::string("\x01\0\0\0\x30\x01", 6) + "\x08" + moreCodes + std::string(steps, '\x18');
    std::string rest("\x70\0\0\0\0", 5);
    put(rest, 1, last - 8 * (steps + 1), 4);
    return table + rest + "\xFF";
}

TEST_CASE("HP's table of the differences between the two BIOS copies is an item that compares them")
{
    std::string first;
    for (UINT32 i = 0; i < 0x12000; i++)
        first += (char)(i * 7 + i / 0x100);
    std::string second = first;
    second[8] = (char)(second[8] + 0x35);
    for (size_t place = 0x10; place <= 0x11FFD; place = place == 0x7C8 ? 0x11FFD : place + 8) {
        const UINT32 value = (UINT8)first[place] + (UINT8)first[place + 1] * 0x100 + 0x130;
        put(second, place, value & 0xFFFF, 2);
    }
    std::string changed = second;
    changed[0x1234] = (char)~changed[0x1234];
    std::string changedMore = changed;
    changedMore[0x1235] = (char)~changedMore[0x1235];
    const std::string table = hpDifferenceTable();
    // The place at 8 twice more, with the differences 1 and 2, the second of which takes back the first
    const std::string more = hpDifferenceTable(248, "\x35\x01\xFF", std::string("\x21\0\x22\0", 4));
    std::string unused = table;
    unused[12] = '\x18'; // No place has the one-byte difference

    const struct {
        std::string table;
        std::string second;
        const char* result; // NULL when there is no item
    } cases[] = {
        { table, second, "Copies match: yes" },
        { more, second, "Copies match: yes" },
        { table, changed, "Copies match: no, 1 byte differs, first at 1234h" },
        { table, changedMore, "Copies match: no, 2 bytes differ, first at 1234h" },
        { table, std::string(0x12000, 'x'), "Copies: not compared, the two copies weren't found" },
        { hpDifferenceTable(248, "\x35\x01"), second, NULL }, // The second one has no place
        { unused, second, NULL },
        { hpDifferenceTable(190), second, NULL },                     // Too few places
        { hpDifferenceTable(248, "\x35", "", 0xEFFD), second, NULL }, // Too small a copy for a BIOS
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        // The copies start at pages, but the table can be anywhere
        const UByteArray image = toBytes(first
                                         + std::string(0x10, '\xFF')
                                         + cases[i].table
                                         + std::string(0xFF0 - cases[i].table.size(), '\xFF')
                                         + cases[i].second
                                         + ffsVolume(std::vector<std::string>(), 0x1000));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        REQUIRE(countItems(model, Types::VendorData) == (cases[i].result ? 1 : 0));
        if (!cases[i].result)
            continue;
        const UModelIndex index = firstItem(model, Types::VendorData);
        CHECK(model.subtype(index) == Subtypes::HpVendorData);
        CHECK(model.name(index) == UString("HP copy difference table"));
        CHECK(model.base(index) == 0x12010);
        CHECK(model.fullSize(index) == cases[i].table.size());
        const std::string info = str(model.info(index)) + "\n";
        CHECK(info.find(cases[i].table == more ? "Copy size: 12000h (73728)\n"
                                                 "Place count: 252\n"
                                                 "One-byte differences: 35h, 01h, FFh\n"
                                                 "Two-byte differences: 0130h\n"
                                               : "Copy size: 12000h (73728)\n"
                                                 "Place count: 250\n"
                                                 "One-byte differences: 35h\n"
                                                 "Two-byte differences: 0130h\n")
              != std::string::npos);
        CHECK(info.find(std::string(cases[i].result) + "\n") != std::string::npos);
    }
}

// The hashes of a part of Intel's FSP as its boot manifest has them
static std::string fspHashes(const UINT8 part, const std::string & data)
{
    UINT8 hash384[SHA384_HASH_SIZE];
    UINT8 hash256[SHA256_HASH_SIZE];
    sha384(data.data(), (unsigned long)data.size(), hash384);
    sha256(data.data(), (unsigned long)data.size(), hash256);
    std::string hashes(13, '\0');
    put(hashes, 0, part, 1);
    put(hashes, 1, sizeof(UINT8) + 2 * sizeof(UINT16) + 8 + sizeof(hash384) + sizeof(hash256), 2);
    put(hashes, 3, 2, 2);
    put(hashes, 5, TCG_HASH_ALGORITHM_ID_SHA384, 2);
    put(hashes, 7, sizeof(hash384), 2);
    hashes = hashes.substr(0, 9) + std::string(reinterpret_cast<const char*>(hash384), sizeof(hash384));
    std::string second(4, '\0');
    put(second, 0, TCG_HASH_ALGORITHM_ID_SHA256, 2);
    put(second, 2, sizeof(hash256), 2);
    return hashes + second + std::string(reinterpret_cast<const char*>(hash256), sizeof(hash256));
}

static std::string fspRange(const UINT32 flags, const UINT32 base, const UINT32 size)
{
    std::string range(12, '\0');
    put(range, 0, flags, 4);
    put(range, 4, base, 4);
    put(range, 8, size, 4);
    return range;
}

// The RSASSA-PSS signature with SHA-256 of the signed bytes of fspManifest, made with the published test key
static const char* fspManifestSignature =
    "0973B3F36A6D31B98D086530F56C8493EB932A267AED9373C0CCB6233AB6251B6AC40DD2BA5A51893B4DEA7A61A03DA4"
    "3602A33DABEC160428BF1F4C1F55F0923C9C0C9EFE0033750B7D982FB3BC7E699C8BAE8AC3187B3283A1FDFAD1BF73AA"
    "7DCA9715736A3F0A06E5496E39DAE2C3E55081C99754952CB5E8D9A850E5FC199700AFDF273729BC6CFC191F32EB6D55"
    "41121FC3DDB97318C8E454C79633FF8CF7B73E5D5119CD23D227E5F7895E43CD46C3085EB262D3CFB714E6345466A97B"
    "0723E25CF261B3A72D63487D2836EED2BD5B88CA29A422E6F3F304FD63FF5A91FBE17A2D974C24F3CB66ED0181CD9C13"
    "52728F4BC59612A5A039B7071B3FCDFD";

// FSP-T is the page before the last one, whose second range the manifest leaves out. The signature header states
// the scheme of PKCS#1 v1.5, as real manifests do
static std::string fspManifest(const std::string & page)
{
    std::string manifest = std::string("__FBMS__\x10\0\0\0\0\0\x31\x14\x26\0\x11\x02", 20)
        + fspHashes(0x0F, "all")
        + std::string("\x01\0\0\0\0\x02", 6)
        + fspHashes(0, page.substr(0, 0x400) + page.substr(0x800))
        + fspHashes(1, "m")
        + std::string("\0\x03", 2)
        + fspRange(0x20000, 0xFFFFE000, 0x400)
        + fspRange(0x30000, 0xFFFFE400, 0x400)
        + fspRange(0x20000, 0xFFFFE800, 0x800)
        + "\x01\x01"
        + fspRange(0x20000, 0, 0x1000);
    put(manifest, 12, manifest.size(), 2);

    const std::string modulus = bytesOfHex(manifestKeyModulus);
    const std::string signature = bytesOfHex(fspManifestSignature);
    std::string key(10, '\0');
    key[0] = 0x10;
    put(key, 1, INTEL_BOOT_GUARD_KEY_ALGORITHM_RSA, 2);
    key[3] = 0x10;
    put(key, 4, modulus.size() * 8, 2);
    put(key, 6, 0x10001, 4);
    std::string signatureHeader(7, '\0');
    put(signatureHeader, 0, TCG_SIGNATURE_SCHEME_ID_RSASSA, 2);
    signatureHeader[2] = 0x10;
    put(signatureHeader, 3, modulus.size() * 8, 2);
    put(signatureHeader, 5, TCG_HASH_ALGORITHM_ID_SHA256, 2);
    return manifest
        + key
        + std::string(modulus.rbegin(), modulus.rend())
        + signatureHeader
        + std::string(signature.rbegin(), signature.rend());
}

TEST_CASE("Intel's FSP boot manifest is an item with its signature and the hash of FSP-T checked")
{
    const std::string page = std::string(0x400, 'T') + std::string(0x400, 'u') + std::string(0x800, 'v');
    std::string leftOut = page;
    leftOut[0x400] = 'x'; // In the range the manifest leaves out
    std::string changed = page;
    changed[0x800] = 'x';
    const std::string manifest = fspManifest(page);
    std::string changedManifest = manifest;
    changedManifest[0x20] = (char)~changedManifest[0x20];
    std::string otherVersion = manifest;
    otherVersion[8] = 0x11;
    const struct {
        std::string manifest;
        std::string page;
        const char* signatureCheck; // NULL when there is no item
        const char* hashCheck;
        bool signatureMessage;
        bool hashMessage;
    } cases[] = {
        { manifest, page, "valid", "valid", false, false },
        { manifest, leftOut, "valid", "valid", false, false },
        { manifest, changed, "valid", "invalid", false, true },
        { changedManifest, page, "invalid", "valid", true, false },
        { otherVersion, page, NULL, NULL, false, false },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = toBytes(cases[i].manifest
                                         + std::string(0x1000 - cases[i].manifest.size(), '\xFF')
                                         + cases[i].page
                                         + topVolume(std::vector<std::string>(), 0, 0x1000));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        REQUIRE(countItems(model, Types::BootGuardManifest) == (cases[i].signatureCheck ? 1 : 0));
        if (!cases[i].signatureCheck)
            continue;
        const UModelIndex index = firstItem(model, Types::BootGuardManifest);
        CHECK(model.subtype(index) == Subtypes::FspManifest);
        CHECK(model.name(index) == UString("Intel FSP boot manifest"));
        CHECK(model.fullSize(index) == manifest.size());
        const std::string results =
            std::string("Signature: ") + cases[i].signatureCheck + "\nFSP-T hash: " + cases[i].hashCheck + "\n";
        CHECK((str(model.info(index)) + "\n").find("Version: 10h\nFSP version: 02.11.0026.1431\n" + results)
              != std::string::npos);
        const std::string security = str(parser.getSecurityInfo());
        CHECK(security.find("Intel FSP boot manifest found at base 0h\n") != std::string::npos);
        CHECK(security.find("FSP-T ranges:\n"
                            "Flags: 00020000h, Address: FFFFE000h, Size: 00000400h\n"
                            "Flags: 00030000h, Address: FFFFE400h, Size: 00000400h, not hashed\n")
              != std::string::npos);
        CHECK(security.find("FSP-M ranges:\nFlags: 00020000h, Offset: 00000000h, Size: 00001000h\n")
              != std::string::npos);
        CHECK(security.find(results) != std::string::npos);
        CHECK(hasMessage(parser, "FSP boot manifest signature is invalid") == cases[i].signatureMessage);
        CHECK(hasMessage(parser, "FSP-T has an invalid hash") == cases[i].hashMessage);
    }
}

TEST_CASE("The FSP boot manifest of another copy of the boot block is checked against that copy")
{
    const std::string page(0x1000, 'T');
    const std::string manifest = fspManifest(page);
    const std::string head = manifest + std::string(0x1000 - manifest.size(), '\xFF');
    const std::string top = topVolume(std::vector<std::string>(), 0, 0x1000);
    const UByteArray image = toBytes(head + std::string(0x1000, 'x') + top + head + page + top);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    REQUIRE(countItems(model, Types::BootGuardManifest) == 2);
    const std::string security = str(parser.getSecurityInfo());
    const size_t first = security.find("Intel FSP boot manifest found at base 0h\n");
    const size_t second = security.find("Intel FSP boot manifest found at base 3000h\n");
    REQUIRE(first < second);
    REQUIRE(second != std::string::npos);
    CHECK(security.find("FSP-T hash: invalid\n", first) < second);
    CHECK(security.find("FSP-T hash: valid\n", second) != std::string::npos);
}

TEST_CASE("Every kind of vendor data and picture has a subtype name")
{
    const struct {
        UINT8 type;
        UINT8 subtype;
        const char* name;
    } cases[] = { { Types::VendorData, Subtypes::AsusVendorData, "ASUS" },
                  { Types::VendorData, Subtypes::InsydeVendorData, "Insyde" },
                  { Types::VendorData, Subtypes::LenovoVendorData, "Lenovo" },
                  { Types::VendorData, Subtypes::HpVendorData, "HP" },
                  { Types::VendorData, Subtypes::SonyVendorData, "Sony" },
                  { Types::VendorData, Subtypes::DellVendorData, "Dell" },
                  { Types::DirectoryTable, Subtypes::DellHashTable, "Dell hashes" },
                  { Types::DirectoryTable, Subtypes::LenovoAreaTable, "Lenovo areas" },
                  { Types::DirectoryTableEntry, Subtypes::LenovoAreaTable, "Lenovo area" },
                  { Types::BootGuardManifest, Subtypes::FspManifest, "FSP manifest" },
                  { Types::Picture, Subtypes::JpegPicture, "JPEG" },
                  { Types::Picture, Subtypes::BmpPicture, "BMP" } };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++)
        CHECK(itemSubtypeToUString(cases[i].type, cases[i].subtype) == UString(cases[i].name));
}

TEST_CASE("Data nobody knows in front of a vendor's block at the end of a volume keeps its message")
{
    const std::string block = std::string("$SIG0F.0A68PVI") + std::string(14, '\0') + std::string(4, '\xFF');
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(volumeEndingWith(std::string(0x200, '\xA5') + block, 0)) == U_SUCCESS);
    CHECK(unknownVolumeData(parser));
    CHECK(countItems(model, Types::VendorData) == 1);
}

TEST_CASE("The two blocks of SMSC keyboard controller firmware in HP laptops are items")
{
    const std::string loader = smscKeyboardFirmware(bytesOfHex(smscKeyboardLoaderStart), 0x7FC);
    const UByteArray image =
        imageWithControllerFirmware(std::string(0x100, '\x11') + loader + "data" + smscKeyboardMainFirmware());
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    REQUIRE(countItems(model, Types::ControllerFirmware) == 2);
    const UModelIndex first = firstItem(model, Types::ControllerFirmware);
    CHECK(model.subtype(first) == Subtypes::KeyboardControllerFirmware);
    CHECK(model.name(first) == UString("SMSC keyboard controller firmware"));
    CHECK(model.text(first).isEmpty());
    CHECK(model.base(first) == 0x100);
    CHECK(model.headerSize(first) == 4);
    CHECK(model.bodySize(first) == 0x7FC);
    CHECK(str(model.info(first)).find("Code size: 7FCh (2044)\nCode checksum: ") != std::string::npos);
    const UModelIndex second = model.index(first.row() + 2, 0, first.parent());
    CHECK(model.name(second) == UString("SMSC keyboard controller firmware"));
    CHECK(model.text(second) == UString("patek"));
    CHECK(model.bodySize(second) == 0xFB5C);
    CHECK(str(model.info(second))
              .find("Project: patek\nBuild date: 02.09.2009\nCode size: FB5Ch (64348)\nCode checksum: ")
          != std::string::npos);
    CHECK(str(model.info(second)).find("h, valid") != std::string::npos);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("SMSC keyboard controller firmware in Samsung laptops takes 64 KB")
{
    std::string firmware = smscKeyboardFirmware(bytesOfHex(smscKeyboardSamsungStart), 0x5DC);
    firmware += std::string(0x1000 - firmware.size(), '\xFF') + "SMCMEC5004Sx" + std::string(0xF000 - 12, '\x3A');
    const UByteArray image = imageWithControllerFirmware(firmware + "data");
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    REQUIRE(countItems(model, Types::ControllerFirmware) == 1);
    const UModelIndex item = firstItem(model, Types::ControllerFirmware);
    CHECK(model.subtype(item) == Subtypes::KeyboardControllerFirmware);
    CHECK(model.name(item) == UString("SMSC keyboard controller firmware"));
    CHECK(model.text(item) == UString("MEC5004"));
    CHECK(model.headerSize(item) == 4);
    CHECK(model.bodySize(item) == 0xFFFC);
    CHECK(str(model.info(item)).find("Chip: SMSC MEC5004\nStart code size: 5DCh (1500)\nStart code checksum: ")
          != std::string::npos);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("SMSC keyboard controller firmware stays padding when its sum or the rest is wrong")
{
    std::string cases[5];
    cases[0] = smscKeyboardFirmware(bytesOfHex(smscKeyboardLoaderStart), 0x7FC);
    cases[0][0x400] ^= 1;
    cases[1] = smscKeyboardFirmware(bytesOfHex(smscKeyboardLoaderStart), 0x7FB);
    cases[2] = smscKeyboardFirmware(bytesOfHex(smscKeyboardSamsungStart), 0x5DC); // Less than 64 KB behind it
    cases[3] = smscKeyboardMainFirmware();
    cases[3][4 + 0x13] ^= 1; // No interrupt vector
    cases[4] = smscKeyboardMainFirmware();
    cases[4][0x1000] ^= 1;
    for (int i = 0; i < 5; i++) {
        CAPTURE(i);
        const UByteArray image = toBytes(ffsVolume(std::vector<std::string>(), 0x1000) + cases[i]);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(countItems(model, Types::ControllerFirmware) == 0);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("Controller firmware is found in the EC region too")
{
    std::vector<std::vector<UINT16>> regions;
    regions.push_back(region(Subtypes::EcRegion, 1, 1));
    regions.push_back(region(Subtypes::BiosRegion, 2, 3));
    std::string image = intelDescriptor(regions);
    image.resize(0x4000, '\xFF');
    image.replace(0x1000, hpControllerFirmware().size(), hpControllerFirmware());
    image.replace(0x2000, 0x1000, ffsVolume(std::vector<std::string>(), 0x1000));
    const UByteArray bytes = toBytes(image);
    TreeModel model;
    FfsParser parser(&model);
    (void)parser.parse(bytes);
    const UModelIndex item = firstItem(model, Types::ControllerFirmware);
    REQUIRE(item.isValid());
    CHECK(model.type(item.parent()) == Types::Region);
    CHECK(model.subtype(item.parent()) == Subtypes::EcRegion);
    CHECK(ParserInvariants(&model).verify(bytes).empty());
}
