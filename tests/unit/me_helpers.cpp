/* me_helpers.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The pieces that test images of Intel ME regions and CSE partitions are built from.
 */

#include "me_helpers.h"

#include "image_helpers.h"
#include "unit_tests.h"
#include "../../common/crypto/sha2.h"
#include "../../common/formats/amd/amd_psp_directory.h"
#include "../../common/ffsparser.h"
#include "../../common/formats/intel/intel_bpdt.h"
#include "../../common/formats/intel/intel_cse_extension.h"
#include "../../common/formats/intel/intel_fpt.h"
#include "../../common/formats/intel/intel_ifwi.h"
#include "../../common/formats/intel/intel_imd.h"
#include "../../common/formats/intel/intel_me_code.h"
#include "../../common/formats/intel/intel_me_manifest.h"
#include "../../common/parserinvariants.h"
#include "../../common/utility.h"
#include "../../common/formats/uefi/uefi_file.h"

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
