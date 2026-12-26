/* insyde_key_file_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 */

#include <cstdio>
#include <string>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../databases.h"
#include "../../ffsparser.h"
#include "../../messages.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../../utility.h"
#include "../uefi/uefi_file.h"
#include "insyde_key_file.h"

namespace {

TEST_SUITE_BEGIN("insyde_key_file");

// Enough for the parser not to call the image too small
static const size_t TEST_VOLUME_SIZE = 0x1000;

// A big-endian number that can be a modulus: odd, and with its highest bit set
static std::string modulus(const size_t size, const char fill = '\x11')
{
    std::string bytes(size, fill);
    bytes[0] = '\xC3';
    return bytes;
}

static std::string listed(const std::string & key)
{
    std::string size(sizeof(UINT32), '\0');
    put(size, 0, key.size(), sizeof(UINT32));
    return size + key;
}

static UByteArray keyFileImage(const std::string & keys)
{
    const std::string guid(INSYDE_KEY_FILE_GUID.constData(), sizeof(EFI_GUID));
    return toBytes(ffsVolume({ ffsFileWithGuid(guid, EFI_FV_FILETYPE_RAW, keys) }, TEST_VOLUME_SIZE));
}

TEST_CASE("Insyde's key file shows each key of its list, or the only one it holds without a size")
{
    const std::string two = listed(modulus(0x100)) + listed(modulus(0x180));
    const UByteArray image = keyFileImage(two);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    REQUIRE(countItems(model, Types::PublicKey) == 2);
    const UModelIndex key = firstItem(model, Types::PublicKey);
    CHECK(str(model.name(key)) == "RSA key");
    CHECK(str(model.info(key)).find("Key size: 2048 bits") != std::string::npos);
    CHECK(model.headerSize(key) == sizeof(UINT32));
    CHECK(model.body(key) == toBytes(modulus(0x100)));
    CHECK(str(model.info(model.index(1, 0, model.parent(key)))).find("Key size: 3072 bits") != std::string::npos);
    CHECK(ParserInvariants(&model).verify(image).empty());

    TreeModel bareModel;
    FfsParser bareParser(&bareModel);
    REQUIRE(bareParser.parse(keyFileImage(modulus(0x100))) == U_SUCCESS);
    REQUIRE(countItems(bareModel, Types::PublicKey) == 1);
    CHECK(bareModel.headerSize(firstItem(bareModel, Types::PublicKey)) == 0);
}

TEST_CASE("Insyde's key file isn't read when something in it can't be a key")
{
    std::string even = modulus(0x100);
    even[0xFF] = '\x10';
    std::string low = modulus(0x100);
    low[0] = '\x43';
    std::string longSize = listed(modulus(0x100));
    put(longSize, 0, 0xFFFFFFFF, sizeof(UINT32));
    const std::string files[] = {
        listed(even),          listed(low), listed(modulus(0x100)) + "x", listed(modulus(0x110)), longSize,
        listed(std::string()), even
    };
    for (size_t i = 0; i < sizeof(files) / sizeof(files[0]); i++) {
        CAPTURE(i);
        const UByteArray image = keyFileImage(files[i]);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(countItems(model, Types::PublicKey) == 0);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("A leaked key in Insyde's key file is reported")
{
    const char path[] = "insyde_key_file_tests.pem";
    const std::string key = modulus(0x100);
    std::vector<std::pair<UString, UByteArray>> leaked;
    leaked.push_back(std::make_pair(UString("Test key, not secret"),
                                    rsa2048PublicKeyPem(reinterpret_cast<const UINT8*>(key.data()))));
    REQUIRE(keyDatabaseExportToFile(path, leaked) == U_SUCCESS);
    initKeyDatabase(path);
    std::remove(path);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(keyFileImage(listed(modulus(0x100, '\x33')) + listed(key))) == U_SUCCESS);
    initKeyDatabase(path); // Which is gone, so that the other tests have no leaked keys
    CHECK(parser.getMessages().size() == 1);
    CHECK(messageLevel(parser, "Key file lists a leaked key (Test key, not secret), which anyone can sign with")
          == MessageLevels::Warning);
    const UModelIndex section = model.parent(firstItem(model, Types::PublicKey));
    REQUIRE(model.rowCount(section) == 2);
    CHECK(str(model.info(model.index(0, 0, section))).find("leaked") == std::string::npos);
    CHECK(str(model.info(model.index(1, 0, section))).find("Key is leaked: Test key") != std::string::npos);
}

TEST_SUITE_END();

}
