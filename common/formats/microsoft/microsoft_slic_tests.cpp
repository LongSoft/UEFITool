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
#include "../../compression/tiano.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../uefi/uefi_file.h"
#include "../uefi/uefi_section.h"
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
        CHECK(countItems(model, Types::SlicData) == (int)!isCut);
    }
}

// The info of the marker of a volume holding the key and the marker given, or the marker alone, and below it what
// its signature covers
// The texts of the parser's messages, each on a line of its own
static std::string messageLines(const FfsParser & parser)
{
    std::string lines;
    const std::vector<Message> messages = parser.getMessages();
    for (size_t i = 0; i < messages.size(); i++)
        lines += "message: " + str(messages[i].text) + "\n";
    return lines;
}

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
            return str(model.info(item)) + "\n" + ownProtections(model, item) + messageLines(parser);
    }
    FAIL("no marker");
    return std::string();
}

TEST_CASE("The signature of a SLIC marker is verified with the key of the image")
{
    const std::string covered = " 8h+2Eh own 36h+80h\n";
    std::string unknown = slicMarker();
    unknown.replace(offsetof(SLIC_MARKER, Signature), 4, "\x12\x34\x56\x78");
    const std::string info = slicMarkerInfo(std::string(), unknown);
    CHECK(info.find("\nSignature: not verified, the image doesn't hold the key") != std::string::npos);
    CHECK(info.find("\nSHA-256 signature not verified" + covered) != std::string::npos);
    CHECK(info.find("message: ") == std::string::npos);

    // A key whose modulus has its highest bit set opens the signature, which this key didn't make
    std::string key = slicPubkey();
    key.replace(offsetof(SLIC_PUBKEY, Modulus), sizeof(SLIC_PUBKEY::Modulus), std::string(128, '\xC5'));
    std::string marker = slicMarker();
    marker.replace(offsetof(SLIC_MARKER, Signature), sizeof(SLIC_MARKER::Signature),
                   "\x22" + std::string(127, '\x21'));
    CHECK(slicMarkerInfo(key, marker).find("\nSignature: invalid") != std::string::npos);
    CHECK(slicMarkerInfo(key, marker).find("\nSHA-256 signature invalid" + covered) != std::string::npos);
    CHECK(slicMarkerInfo(key, marker).find("\nmessage: Signature of the SLIC marker is invalid\n")
          != std::string::npos);
}

// A key made for this test, whose private half was deleted after it signed the marker of slicMarker(). The
// modulus is written most significant byte first, as the signature is
static const char* const TEST_KEY_MODULUS = "AEDBC2FAA23CCD6EB9651CF938359207F61157685C8B15C96EEFC86B10C1E24C"
                                            "F0F656D757401FB652A872A30DD884434B2A52F72960E081AE7FE5AFE8C50C81"
                                            "1D9070373031833BDD38D82D5B810132E45DA2773F75FCE522039F33F66AE93A"
                                            "5740B1B84011B5EEAE473964D226E6330B3D28E182628504672D71ED601DF383";
static const char* const TEST_MARKER_SIGNATURE =
    "135DBB72EA43CD3D0FCF044B92F8E8CF1D277514A6AB12CC6C535F53A9BBEFA6"
    "FE4A784D1A22E2CF35385CE93B08339F18138EB219763BFF01D5CA6FD7C237D4"
    "6A5F7FEF417B1ABE6FD972191DFDC4374246EB2F55BD23A62B38855D769B4162"
    "633900E5559A17484DCA921B5D208FA31C4EF8CAC6027FEED0CB9EA9B6C15E1D";

// The info of both items in the files of a volume, a file for each
static std::string slicFilesInfo(const std::string & key, const std::string & marker)
{
    const UByteArray image = toBytes(topVolume(
        { ffsFile(0x61, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, key)),
          ffsFile(0x62, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, "Data" + marker + key)) }));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    CHECK(countItems(model, Types::SlicData) == 3);
    const UModelIndex volume = firstItem(model, Types::Volume);
    const UModelIndex keyItem = firstItem(model, Types::SlicData, model.index(0, 0, volume));
    const UModelIndex markerItem = firstItem(model, Types::SlicData, model.index(1, 0, volume));
    CHECK(model.subtype(keyItem) == Subtypes::PubkeySlicData);
    CHECK(model.subtype(markerItem) == Subtypes::MarkerSlicData);
    // Nothing ties the files to their places, nor the items in them
    return str(model.info(keyItem))
        + "\n"
        + str(model.info(markerItem))
        + "\n"
        + ownProtections(model, markerItem)
        + messageLines(parser);
}

TEST_CASE("A SLIC key and marker in files are items too, and are not set when both hold the same data")
{
    const std::string filler = std::string(16, '\0') + std::string(112, '\x5A');
    std::string key = slicPubkey();
    std::string marker = slicMarker();
    marker.replace(offsetof(SLIC_MARKER, Signature), filler.size(), filler);
    key.replace(offsetof(SLIC_PUBKEY, Modulus), filler.size(), filler);
    const std::string unset = slicFilesInfo(key, marker);
    CHECK(unset.find("\nExponent: 00010001h\nModulus: not set") != std::string::npos);
    CHECK(unset.find("\nSignature: not set") != std::string::npos);
    CHECK(unset.find("signature") == std::string::npos);
    CHECK(unset.find("SLIC marker is invalid") == std::string::npos);

    // The zeros at the start are none of a signature, whatever the key has
    CHECK(slicFilesInfo(slicPubkey(), marker).find("\nSignature: not set") != std::string::npos);

    // Other data than that of an unset key can be a signature, whose key isn't there
    marker[offsetof(SLIC_MARKER, Signature)] = '\1';
    CHECK(slicFilesInfo(key, marker).find("\nSignature: not verified, the image doesn't hold the key")
          != std::string::npos);

    // An odd modulus is that of a key
    key[offsetof(SLIC_PUBKEY, Modulus)] = '\1';
    const std::string set = slicFilesInfo(key, marker);
    CHECK(set.find("\nModulus: not set") == std::string::npos);
    CHECK(set.find("\nSignature: invalid") != std::string::npos);
    CHECK(set.find("\nmessage: Signature of the SLIC marker is invalid\n") != std::string::npos);

    // Bytes of one value are no signature either
    marker.replace(offsetof(SLIC_MARKER, Signature), filler.size(), std::string(filler.size(), '\xFF'));
    CHECK(slicFilesInfo(key, marker).find("\nSignature: not set") != std::string::npos);
}

TEST_CASE("A SLIC marker that the key of the image signed is valid")
{
    const std::string modulus = bytesOfHex(TEST_KEY_MODULUS);
    std::string key = slicPubkey();
    key.replace(offsetof(SLIC_PUBKEY, Modulus), modulus.size(), std::string(modulus.rbegin(), modulus.rend()));
    std::string marker = slicMarker();
    marker.replace(offsetof(SLIC_MARKER, Signature), sizeof(SLIC_MARKER::Signature),
                   bytesOfHex(TEST_MARKER_SIGNATURE));
    CHECK(slicMarkerInfo(key, marker).find("\nSignature: valid") != std::string::npos);
    CHECK(slicMarkerInfo(key, marker).find("\nSHA-256 signature valid 8h+2Eh own 36h+80h\n") != std::string::npos);

    CHECK(slicFilesInfo(key, marker).find("\nSignature: valid\nSigning key: SLIC pubkey at base ")
          != std::string::npos);
    CHECK(slicFilesInfo(key, marker).find("SLIC marker is invalid") == std::string::npos);

    // A key in packed data is named by its file, as it has no address
    const std::string packed = ffsSection(EFI_SECTION_RAW, key);
    const UByteArray stream = tianoCompress(toBytes(packed), COMPRESSION_ALGORITHM_TIANO);
    const std::string keyFile =
        ffsFile(0x61, EFI_FV_FILETYPE_FREEFORM, compressedSection(stream, (UINT32)packed.size()));
    const UByteArray image = toBytes(
        topVolume({ keyFile, ffsFile(0x62, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, marker)) }));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex markerFile = model.index(1, 0, firstItem(model, Types::Volume));
    CHECK(str(model.info(firstItem(model, Types::SlicData, markerFile)))
              .find("\nSignature: valid\nSigning key: in file 61616161-6161-6161-6161-616161616161")
          != std::string::npos);

    // One byte of the signed data changed
    marker[offsetof(SLIC_MARKER, OemId)] = 'X';
    CHECK(slicMarkerInfo(key, marker).find("\nSignature: invalid") != std::string::npos);
}

TEST_SUITE_END();

}
