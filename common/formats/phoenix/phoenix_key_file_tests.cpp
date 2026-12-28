/* phoenix_key_file_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 */

#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../messages.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../../utility.h"
#include "../uefi/uefi_file.h"
#include "phoenix_key_file.h"

namespace {

TEST_SUITE_BEGIN("phoenix_key_file");

static const UINT32 KEY_SIZE = 0x180;

// The modulus starts with its lowest byte
static std::string keyFile(const UINT32 bits = KEY_SIZE * 8, const UINT32 size = KEY_SIZE)
{
    std::string file(sizeof(PHOENIX_KEY_HEADER), '\0');
    put(file, offsetof(PHOENIX_KEY_HEADER, KeyBits), bits, 4);
    put(file, offsetof(PHOENIX_KEY_HEADER, ModulusSize), size, 4);
    put(file, offsetof(PHOENIX_KEY_HEADER, BlockSize), size, 4);
    put(file, offsetof(PHOENIX_KEY_HEADER, KeyType), 2, 4);
    put(file, offsetof(PHOENIX_KEY_HEADER, KeyFlags), 5, 4);
    return file + "\x11" + std::string(KEY_SIZE - 2, '\x22') + "\xC3";
}

static UByteArray keyFileImage(const std::string & file)
{
    const std::string guid(PHOENIX_KEY_FILE_GUID.constData(), sizeof(EFI_GUID));
    return toBytes(ffsVolume({ ffsFileWithGuid(guid, EFI_FV_FILETYPE_RAW, file) }));
}

TEST_CASE("Phoenix's key file shows its key")
{
    const UByteArray image = keyFileImage(keyFile());
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex key = firstItem(model, Types::PublicKey);
    REQUIRE(key.isValid());
    CHECK(str(model.name(key)) == "RSA key");
    CHECK(str(model.info(key))
              .find("Key size: 3072 bits\nKey type: 2h (public)\nKey flags: 5h (exportable, signature)")
          != std::string::npos);
    CHECK(model.headerSize(key) == sizeof(PHOENIX_KEY_HEADER));
    CHECK(model.bodySize(key) == KEY_SIZE);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("The numbers of Phoenix's key that have no name are shown as they are")
{
    std::string file = keyFile();
    put(file, offsetof(PHOENIX_KEY_HEADER, KeyType), 7, 4);
    put(file, offsetof(PHOENIX_KEY_HEADER, KeyFlags), 0x1A, 4);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(keyFileImage(file)) == U_SUCCESS);
    const UModelIndex key = firstItem(model, Types::PublicKey);
    REQUIRE(key.isValid());
    CHECK(str(model.info(key)).find("\nKey type: 7h (unknown)\nKey flags: 1Ah (encryption, hashing, unknown 10h)")
          != std::string::npos);
}

TEST_CASE("Phoenix's key file isn't read when its sizes don't fit, or when it holds no modulus")
{
    std::string even = keyFile();
    even[sizeof(PHOENIX_KEY_HEADER)] = '\x10';
    const std::string files[] = { keyFile(2048),          keyFile(KEY_SIZE * 8, KEY_SIZE - 1),
                                  keyFile() + "x",        keyFile().substr(0, sizeof(PHOENIX_KEY_HEADER)),
                                  keyFile().substr(0, 3), even };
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

TEST_CASE("A leaked key in Phoenix's key file is reported")
{
    for (int isLeaked = 0; isLeaked < 2; isLeaked++) {
        CAPTURE(isLeaked);
        std::string modulus = keyFile().substr(sizeof(PHOENIX_KEY_HEADER));
        modulus[1] ^= (char)(1 - isLeaked);
        const LeakedTestKey leaked("phoenix_key_file_tests.pem", rsaPublicKeyPem(modulus, 0x10001));
        const UByteArray image = keyFileImage(keyFile());
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex key = firstItem(model, Types::PublicKey);
        REQUIRE(key.isValid());
        CHECK(itemsWithMessage(parser, PhoenixMessages::UpdateKeyLeaked)
              == std::vector<UModelIndex>((size_t)isLeaked, key));
        CHECK((str(model.info(key)).find("Key is leaked: Test key, not secret") != std::string::npos)
              == (isLeaked != 0));
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_SUITE_END();

}
