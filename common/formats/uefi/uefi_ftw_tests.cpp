/* uefi_ftw_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of the stores for fault tolerant writes.
 */

#include <string>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../nvramparser.h"
#include "../../parserinvariants.h"
#include "../../third-party/zlib/zlib.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "uefi_ftw.h"

namespace {

TEST_SUITE_BEGIN("uefi_ftw");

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

TEST_CASE("The checksum of an FTW header includes the reserved bits, and takes erased bits as set")
{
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
        std::string volume = nvramVolume(header);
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
        REQUIRE(parser.parse(toBytes(nvramVolume(header))) == U_SUCCESS);
        CHECK(str(model.info(firstItem(model, Types::FtwStore))).find(cases[i].info) != std::string::npos);
    }
}

TEST_CASE("An FTW header written over the 32-bit one of the same store without an erase is told by its checksum")
{
    // Flash keeps the bits that are set in both. The store is the 2000h bytes of the 32-bit one, or 20h more
    const std::string over32 = ftwStoreHeader(0x1FE4, 4) + std::string(4, '\xFF');
    for (int sameStore = 0; sameStore < 2; sameStore++) {
        CAPTURE(sameStore);
        const int queueSize = sameStore ? 0x1FE0 : 0x2000;
        std::string header = ftwStoreHeader(queueSize, 8);
        const UINT32 right = (UINT32)((UINT8)header[0x10]
                                      | (UINT8)header[0x11] << 8
                                      | (UINT8)header[0x12] << 16
                                      | (UINT32)(UINT8)header[0x13] << 24);
        for (size_t i = 0x10; i < 0x14; i++)
            header[i] = (char)(header[i] & over32[i]);
        const UByteArray image = toBytes(nvramVolume(header));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(countItems(model, Types::FtwStore) == sameStore);
        CHECK(hasMessage(parser, "FTW store candidate at offset 100h can't be parsed") == (sameStore == 0));
        if (!sameStore)
            continue;
        const std::string info = str(model.info(firstItem(model, Types::FtwStore)));
        CHECK(info.find(str(usprintf(
                  "h, invalid, should be %08Xh\n  Not erased: written over the one of a 32-bit header", right)))
              != std::string::npos);
        CHECK(hasMessage(parser, "FTW store at offset 100h is cut at the end of the volume"));
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("An FTW store that runs past the end of its volume is cut there when its header is valid")
{
    const std::string headers[] = { ftwStoreHeader(0x1FE4, 4), ftwStoreHeader(0x1FE0, 8),
                                    ftwStoreHeader(0xFFFFFFFFFFFFFFF0ULL, 8), ftwStoreHeader(0x100000100ULL, 8) };
    const char* messages[] = {
        "FTW store at offset 100h is cut at the end of the volume: its write queue is 1FE4h bytes, 1EE4h fit",
        "FTW store at offset 100h is cut at the end of the volume: its write queue is 1FE0h bytes, 1EE0h fit",
        "its write queue is FFFFFFFFFFFFFFF0h bytes, 1EE0h fit",
        "its write queue is 100000100h bytes, 1EE0h fit",
    };
    for (size_t i = 0; i < sizeof(messages) / sizeof(messages[0]); i++) {
        CAPTURE(i);
        const UByteArray image = toBytes(nvramVolume(headers[i] + "queue"));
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
    REQUIRE(parser.parse(toBytes(nvramVolume(damaged))) == U_SUCCESS);
    CHECK(countItems(model, Types::FtwStore) == 0);
    CHECK(hasMessage(parser, "FTW store candidate at offset 100h can't be parsed"));
}

TEST_CASE("A store begins with the GUID of its volume or of a working block")
{
    struct SignatureCase {
        std::string signature;
        bool isStore;
    };
    const std::string edk2(EDKII_WORKING_BLOCK_SIGNATURE_GUID.constData(), 16);
    const std::string vss2(VSS2_WORKING_BLOCK_SIGNATURE_GUID.constData(), 16);
    const std::string volume(NVRAM_MAIN_STORE_VOLUME_GUID.constData(), 16);
    const SignatureCase cases[] = {
        { edk2, true },
        { vss2, true },
        { volume, true },
        { edk2.substr(0, 15) + "\x11", false },
        { volume.substr(0, 15) + "\x11", false },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const std::string header = cases[i].signature + ftwStoreHeader(0x1E0, 8).substr(16);
        const UByteArray image = toBytes(nvramVolume(header));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(countItems(model, Types::FtwStore) == (int)cases[i].isStore);
        if (!cases[i].isStore) {
            CHECK(parser.getMessages().empty());
            continue;
        }
        const UModelIndex store = firstItem(model, Types::FtwStore);
        CHECK(str(model.name(store)) == "FTW store");
        CHECK(model.offset(store) == 0x100);
        CHECK(model.bodySize(store) == 0x1E0);
        // A size that fits isn't worth a line, and a wrong checksum is no reason to reject the store
        CHECK_FALSE(str(model.info(store)).find("Write queue size") != std::string::npos);
        const std::string info = str(model.info(store));
        const bool isInvalid =
            info.find("h, invalid, should be ", info.find("\nHeader CRC32: ")) != std::string::npos;
        CHECK(isInvalid == (i != 2));
        CHECK(parser.getMessages().size() == (size_t)isInvalid);
        CHECK((messagePosition(parser, FtwMessages::ChecksumInvalid) == 0) == isInvalid);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("The size of the queue tells whether it has 4 or 8 bytes")
{
    for (UINT32 sizeInUnit = 0; sizeInUnit < 0x10; sizeInUnit++) {
        CAPTURE(sizeInUnit);
        const bool is32Bit = sizeInUnit == 4;
        const bool isKnown = sizeInUnit == 0 || is32Bit;
        size_t queueSizeBytes = 8;
        size_t headerSize = sizeof(EFI_FAULT_TOLERANT_WORKING_BLOCK_HEADER64);
        if (is32Bit) {
            queueSizeBytes = 4;
            headerSize = sizeof(EFI_FAULT_TOLERANT_WORKING_BLOCK_HEADER32);
        }
        TreeModel model;
        FfsParser parser(&model);
        const std::string header = ftwStoreHeader(0x100 + sizeInUnit, queueSizeBytes);
        REQUIRE(parser.parse(toBytes(nvramVolume(header))) == U_SUCCESS);
        CHECK(countItems(model, Types::FtwStore) == (int)isKnown);
        const std::string text = "Can not determine FTW store size for candidate at offset 100h";
        CHECK(messageCount(parser, text) == (size_t)!isKnown);
        if (!isKnown) {
            CHECK(messageLevel(parser, text) == MessageLevels::Error);
            continue;
        }
        const UModelIndex store = firstItem(model, Types::FtwStore);
        CHECK(model.headerSize(store) == headerSize);
        CHECK(model.bodySize(store) == 0x100 + sizeInUnit);
    }
}

TEST_CASE("A store that ends with its volume isn't cut, even when its checksum is wrong")
{
    for (int i = 0; i < 2; i++) {
        CAPTURE(i);
        std::string header = ftwStoreHeader(0x1EE0, 8);
        header[0x10] = (char)(header[0x10] ^ i);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(nvramVolume(header))) == U_SUCCESS);
        const UModelIndex store = firstItem(model, Types::FtwStore);
        CHECK(model.bodySize(store) == 0x1EE0);
        const std::string text = "FTW store header checksum is invalid";
        CHECK(parser.getMessages().size() == (size_t)i);
        CHECK(countMessages(parser, text, store) == (size_t)i);
        if (i == 1)
            CHECK(messageLevel(parser, text) == MessageLevels::Error);
    }
}

TEST_CASE("A store needs its whole header, and can consist of it alone")
{
    const std::string headers[] = { ftwStoreHeader(0x1FE4, 4), ftwStoreHeader(0, 8) };
    for (size_t i = 0; i < 2; i++) {
        for (size_t missing = 0; missing < 2; missing++) {
            CAPTURE(i);
            CAPTURE(missing);
            const std::string header = headers[i].substr(0, headers[i].size() - missing);
            std::string volume = nvramVolume(std::string());
            volume.replace(volume.size() - header.size(), header.size(), header);
            const UByteArray image = toBytes(volume);
            TreeModel model;
            FfsParser parser(&model);
            REQUIRE(parser.parse(image) == U_SUCCESS);
            CHECK(countItems(model, Types::FtwStore) == (int)(missing == 0));
            CHECK(ParserInvariants(&model).verify(image).empty());
        }
    }
}

TEST_SUITE_END();

}
