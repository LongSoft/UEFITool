/* uefi_trusted_key_hash_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the check of the key hashes a module accepts.
 */

#include <cstdio>
#include <string>
#include <utility>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffs.h"
#include "../../ffsparser.h"
#include "../../keydatabase.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../../utility.h"
#include "uefi_file.h"
#include "uefi_section.h"
#include "uefi_trusted_key_hash.h"

namespace {

TEST_SUITE_BEGIN("uefi_trusted_key_hash");

static const char WARNING[] = "Image trusts a leaked key for RSA2048/SHA256 signatures (Test key, not secret), "
                              "anyone can sign sections and capsules it accepts";

// A big-endian modulus whose top bit is set, so that its DER integer starts with a zero byte the hash leaves out
static std::string leakedModulus()
{
    return std::string(1, '\xC5') + std::string(0xFF, '\x5A');
}

static void loadLeakedKey()
{
    const char path[] = "uefi_trusted_key_hash_tests.pem";
    const std::string modulus = leakedModulus();
    std::vector<std::pair<UString, UByteArray>> leaked;
    leaked.push_back(std::make_pair(UString("Test key, not secret"),
                                    rsa2048PublicKeyPem(reinterpret_cast<const UINT8*>(modulus.data()))));
    REQUIRE(keyDatabaseExportToFile(path, leaked) == U_SUCCESS);
    initKeyDatabase(path);
    std::remove(path);
}

// A driver whose image section, a PE32 or a TE one, holds the data after its code
static UByteArray driverHolding(const bool te, const std::string & data)
{
    const std::string section = te ? teSection(0x10000, 0x1E0, 0) : pe32Section(0x10000, 0, 0);
    const UINT8 type = te ? EFI_SECTION_TE : EFI_SECTION_PE32;
    const std::string image = ffsSection(type, section.substr(4) + data);
    return toBytes(ffsVolume({ ffsFile(0x31, EFI_FV_FILETYPE_DRIVER, image) }, 0x1000));
}

static std::string rsaGuid()
{
    return std::string(EFI_CERT_TYPE_RSA2048_SHA256_GUID.constData(), 16);
}

TEST_CASE("A module that trusts a leaked key for RSA2048/SHA256 signatures is reported")
{
    loadLeakedKey();
    const std::string hash = sha2(leakedModulus(), false);
    for (int te = 0; te < 2; te++) {
        CAPTURE(te);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(driverHolding(te == 1, rsaGuid() + std::string(16, '\0') + hash)) == U_SUCCESS);
        CHECK(parser.getMessages().size() == 1);
        CHECK(messageLevel(parser, WARNING) == MessageLevels::Warning);
        const UModelIndex file = firstItem(model, Types::File);
        REQUIRE(file.isValid());
        const std::string info = str(model.info(model.index(0, 0, file)));
        CHECK(info.find("\nTrusted key is leaked: Test key") != std::string::npos);
    }
    initKeyDatabase(
        "uefi_trusted_key_hash_tests.pem"); // Which is gone, so that the other tests have no leaked keys
}

TEST_CASE("Only a module that checks RSA2048/SHA256 signatures, and only a leaked key's hash, is reported")
{
    loadLeakedKey();
    const std::string hash = sha2(leakedModulus(), false);
    const std::string otherHash = sha2(std::string(0x100, '\x5A'), false);
    const std::string cases[] = { hash + std::string(16, '\0'), rsaGuid() + otherHash };
    for (int i = 0; i < 2; i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(driverHolding(false, cases[i])) == U_SUCCESS);
        CHECK(messageLevel(parser, WARNING) == -1);
    }
    initKeyDatabase("uefi_trusted_key_hash_tests.pem");
}

TEST_SUITE_END();

}
