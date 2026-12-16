/* microsoft_slic_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of the keys and markers of the software licensing table.
 */

#include <cstddef>
#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "microsoft_slic.h"

namespace {

TEST_SUITE_BEGIN("microsoft_slic");

static std::string slicPubkey()
{
    std::string key(sizeof(SLIC_PUBKEY), '\0');
    put(key, offsetof(SLIC_PUBKEY, Size), key.size(), 4);
    put(key, offsetof(SLIC_PUBKEY, KeyType), 0x06, 1);
    put(key, offsetof(SLIC_PUBKEY, Version), 0x02, 1);
    put(key, offsetof(SLIC_PUBKEY, Algorithm), 0x2400, 4);
    put(key, offsetof(SLIC_PUBKEY, Magic), SLIC_PUBKEY_MAGIC, 4);
    put(key, offsetof(SLIC_PUBKEY, BitLength), 0x400, 4);
    put(key, offsetof(SLIC_PUBKEY, Exponent), 0x10001, 4);
    return key;
}

static std::string slicMarker()
{
    std::string marker(sizeof(SLIC_MARKER), '\0');
    put(marker, offsetof(SLIC_MARKER, Type), SLIC_MARKER_TYPE, 4);
    put(marker, offsetof(SLIC_MARKER, Size), marker.size(), 4);
    put(marker, offsetof(SLIC_MARKER, Version), 0x20000, 4);
    marker.replace(offsetof(SLIC_MARKER, OemId), 6, "VENDOR");
    marker.replace(offsetof(SLIC_MARKER, OemTableId), 8, "BOARD   ");
    put(marker, offsetof(SLIC_MARKER, WindowsFlag), SLIC_MARKER_WINDOWS_FLAG, 8);
    put(marker, offsetof(SLIC_MARKER, SlicVersion), 0x20001, 4);
    return marker;
}

TEST_CASE("A public key and a marker in an NVRAM volume are items, with the bytes around them as they were")
{
    const std::string key = slicPubkey();
    const std::string marker = slicMarker();
    const UByteArray image = toBytes(nvramVolume(key + std::string(3, '\x11') + marker));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(parser.getMessages().empty());
    const UModelIndex volume = firstItem(model, Types::Volume);
    REQUIRE(model.rowCount(volume) == 5);

    const UModelIndex keyItem = model.index(1, 0, volume);
    CHECK(model.type(keyItem) == Types::SlicData);
    CHECK(model.subtype(keyItem) == Subtypes::PubkeySlicData);
    CHECK(model.name(keyItem) == UString("SLIC pubkey"));
    CHECK(itemSubtypeToUString(Types::SlicData, Subtypes::PubkeySlicData) == UString("Public key"));
    CHECK((model.header(keyItem) == toBytes(key)));
    CHECK(model.fixed(keyItem));
    CHECK(str(model.info(keyItem))
              .find("\nType: 0h\nKey type: 06h\nVersion: 02h\nAlgorithm: 00002400h\n"
                    "Magic: RSA1\nBit length: 00000400h\nExponent: 00010001h")
          != std::string::npos);

    CHECK(model.type(model.index(2, 0, volume)) == Types::Padding);
    CHECK(model.bodySize(model.index(2, 0, volume)) == 3);

    const UModelIndex markerItem = model.index(3, 0, volume);
    CHECK(model.type(markerItem) == Types::SlicData);
    CHECK(model.subtype(markerItem) == Subtypes::MarkerSlicData);
    CHECK(model.name(markerItem) == UString("SLIC marker"));
    CHECK(itemSubtypeToUString(Types::SlicData, Subtypes::MarkerSlicData) == UString("Marker"));
    CHECK((model.header(markerItem) == toBytes(marker)));
    CHECK(model.fixed(markerItem));
    CHECK(str(model.info(markerItem))
              .find("\nType: 1h\nVersion: 00020000h\nOEM ID: VENDOR\nOEM table ID: BOARD   \n"
                    "Windows flag: WINDOWS \nSLIC version: 00020001h")
          != std::string::npos);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("Data with another value in a fixed field is neither a public key nor a marker")
{
    struct DamagedSlicData {
        bool isKey;
        size_t offset;
    };
    const DamagedSlicData cases[] = {
        { true, offsetof(SLIC_PUBKEY, Type) },      { true, offsetof(SLIC_PUBKEY, Size) },
        { true, offsetof(SLIC_PUBKEY, Magic) + 3 }, { false, offsetof(SLIC_MARKER, Type) + 1 },
        { false, offsetof(SLIC_MARKER, Size) },     { false, offsetof(SLIC_MARKER, WindowsFlag) + 7 },
        { false, offsetof(SLIC_MARKER, Reserved) }, { false, offsetof(SLIC_MARKER, Reserved) + 15 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string data = cases[i].isKey ? slicPubkey() : slicMarker();
        data[cases[i].offset] = (char)(data[cases[i].offset] + 1);
        const UByteArray image = toBytes(nvramVolume(data));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(countItems(model, Types::SlicData) == 0);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("A public key and a marker cut short by the end of their volume are not items")
{
    for (int i = 0; i < 4; i++) {
        CAPTURE(i);
        const bool isCut = i % 2 != 0;
        const std::string data = i < 2 ? slicPubkey() : slicMarker();
        std::string volume = nvramVolume(std::string());
        const size_t length = data.size() - isCut;
        volume.replace(volume.size() - length, length, data.substr(0, length));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(volume)) == U_SUCCESS);
        CHECK(countItems(model, Types::SlicData) == !isCut);
    }
}

// The info of the marker of a volume holding the key and the marker given, or the marker alone
static std::string slicMarkerInfo(const std::string & key, const std::string & marker)
{
    const UByteArray image = toBytes(nvramVolume(key + marker));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex volume = firstItem(model, Types::Volume);
    for (int i = 0; i < model.rowCount(volume); i++) {
        const UModelIndex item = model.index(i, 0, volume);
        if (model.subtype(item) == Subtypes::MarkerSlicData)
            return str(model.info(item));
    }
    FAIL("no marker");
    return std::string();
}

TEST_CASE("The signature of a SLIC marker is verified with the key of the image")
{
    CHECK(slicMarkerInfo(std::string(), slicMarker())
              .find("\nSignature: not verified, the image doesn't hold the key")
          != std::string::npos);

    // A key whose modulus has its highest bit set opens the signature, which this key didn't make
    std::string key = slicPubkey();
    key.replace(offsetof(SLIC_PUBKEY, Modulus), sizeof(SLIC_PUBKEY::Modulus), std::string(128, '\xC5'));
    std::string marker = slicMarker();
    marker.replace(offsetof(SLIC_MARKER, Signature), sizeof(SLIC_MARKER::Signature), std::string(128, '\x21'));
    CHECK(slicMarkerInfo(key, marker).find("\nSignature: invalid") != std::string::npos);
}

TEST_SUITE_END();

}
