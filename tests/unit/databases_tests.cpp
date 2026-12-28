/* databases_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The leaked keys file is read as OpenSSL writes keys, and the parsers look keys up by the PEM texts they make,
 so a key matches whatever byte order its format stores it in.
 */

#include <cstdio>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

#include "unit_tests.h"
#include "../../common/databases.h"
#include "../../common/utility.h"

namespace {

// The 1024-bit key with the exponent 17 of the PEM test, as OpenSSL writes it, and its modulus as Intel stores it
static const char opensslPem[] = "-----BEGIN PUBLIC KEY-----\n"
                                 "MIGdMA0GCSqGSIb3DQEBAQUAA4GLADCBhwKBgQCYmKIztOj0Zi4OBvI0Qn8+er68\n"
                                 "cZJMCxDRMbtQuJTuvdTosC+V3i27sy7dBp4zhBcEyW8Csh4cjGjTe/spbmS+B2B2\n"
                                 "Vl+9RvrAlpxQfcJjCqOCI+GreG8Btc076FubH3zSsGaWX28GKrIq1HntLBOq8znQ\n"
                                 "m0+aliK47MiKXS3b/wIBEQ==\n"
                                 "-----END PUBLIC KEY-----\n";

static std::string modulus()
{
    static const char hex[] =
        "FFDB2D5D8AC8ECB822969A4F9BD039F3AA132CED79D42AB22A066F5F9666B0D27C1F9B5BE83BCDB5016F78ABE12382A30A63C27D"
        "509C96C0FA46BD5F56766007BE646E29FB7BD3688C1C1EB2026FC9041784339E06DD2EB3BB2DDE952FB0E8D4BDEE94B850BB31D1"
        "100B4C9271BCBE7A3E7F4234F2060E2E66F4E8B433A29898";
    std::string result;
    for (size_t i = 0; hex[i] && hex[i + 1]; i += 2)
        result += (char)std::stoi(std::string(hex + i, 2), NULL, 16);
    return result;
}

// Writes a keys file into the working directory and loads it
static UINT32 load(const std::string & text)
{
    const char path[] = "databases_tests.pem";
    {
        std::ofstream file(path, std::ios::binary | std::ios::trunc);
        file << text;
    }
    UINT32 entries = 0;
    initKeyDatabase(path, &entries);
    std::remove(path);
    return entries;
}

TEST_CASE("a leaked key is found by the PEM text the parsers make, with the line before it")
{
    REQUIRE(load(std::string("# A comment\n\nTest key, private key published\n") + opensslPem) == 1);
    CHECK(str(leakedKeyLookup(rsaPublicKeyPem(modulus(), 17))) == "Test key, private key published");

    // The same modulus with another exponent is another key, and nothing is no key
    CHECK(leakedKeyLookup(rsaPublicKeyPem(modulus(), 0x10001)).isEmpty());
    CHECK(leakedKeyLookup(UByteArray()).isEmpty());
}

TEST_CASE("the keys file may have Windows line breaks, and a key without a description is left out")
{
    std::string crlf;
    for (const char* c = opensslPem; *c; c++)
        crlf += (*c == '\n') ? std::string("\r\n") : std::string(1, *c);
    CHECK(load("Test key\r\n" + crlf) == 1);
    CHECK(str(leakedKeyLookup(rsaPublicKeyPem(modulus(), 17))) == "Test key");

    CHECK(load(std::string("# Only a comment\n") + opensslPem) == 0);
    CHECK(leakedKeyLookup(rsaPublicKeyPem(modulus(), 17)).isEmpty());
}

TEST_CASE("every key in the shipped leaked keys file loads")
{
    std::ifstream file(UEFITOOL_LEAKED_KEYS);
    REQUIRE(file);
    UINT32 blocks = 0;
    std::string line;
    while (std::getline(file, line)) {
        if (line == "-----BEGIN PUBLIC KEY-----")
            blocks++;
    }
    UINT32 entries = 0;
    initKeyDatabase(UEFITOOL_LEAKED_KEYS, &entries);
    CHECK(blocks > 0);
    CHECK(entries == blocks);
    initKeyDatabase("", &entries);
    CHECK(entries == 0);
}

TEST_CASE("exported keys load back as a leaked keys list with their descriptions")
{
    std::vector<std::pair<UString, UByteArray>> keys;
    keys.push_back(std::make_pair(UString("Key Manifest key from image.bin"), rsaPublicKeyPem(modulus(), 17)));
    keys.push_back(std::make_pair(UString("Boot Policy key from image.bin"), rsaPublicKeyPem(modulus(), 0x10001)));
    const char path[] = "databases_tests_export.pem";
    REQUIRE(keyDatabaseExportToFile(path, keys) == U_SUCCESS);

    UINT32 entries = 0;
    initKeyDatabase(path, &entries);
    std::remove(path);
    CHECK(entries == 2);
    CHECK(str(leakedKeyLookup(rsaPublicKeyPem(modulus(), 17))) == "Key Manifest key from image.bin");
    CHECK(str(leakedKeyLookup(rsaPublicKeyPem(modulus(), 0x10001))) == "Boot Policy key from image.bin");
}

TEST_CASE("the entries of a file are counted without loading it")
{
    const char path[] = "databases_tests.txt";
    REQUIRE(load(std::string("Test key\n") + opensslPem) == 1);
    {
        std::ofstream file(path, std::ios::binary | std::ios::trunc);
        file << "8C8CE578-8A3D-4F1C-9935-896185C32DD3,FFSv2 volume\n";
    }
    CHECK(guidsInFile(path) == 1);
    CHECK(leakedKeysInFile(path) == 0);
    std::remove(path);
    CHECK(guidsInFile(path) == 0);

    EFI_GUID listed = { };
    REQUIRE(ustringToGuid(UString("8C8CE578-8A3D-4F1C-9935-896185C32DD3"), listed));
    CHECK(guidDatabaseLookup(listed).isEmpty());
    CHECK(str(leakedKeyLookup(rsaPublicKeyPem(modulus(), 17))) == "Test key");
    CHECK(load("") == 0);
}

TEST_CASE("the GUID database names the GUIDs of its file and no others")
{
    const char path[] = "databases_tests.csv";
    {
        std::ofstream file(path, std::ios::binary | std::ios::trunc);
        file << "# GUID,name\n8C8CE578-8A3D-4F1C-9935-896185C32DD3,FFSv2 volume\n";
        // Lines without a whole GUID are left out
        file << ",no GUID\n7A9354D9-0468,a part of a GUID\n";
    }
    UINT32 entries = 0;
    initGuidDatabase(path, &entries);
    std::remove(path);
    CHECK(entries == 1);

    EFI_GUID listed = { };
    EFI_GUID other = { };
    REQUIRE(ustringToGuid(UString("8C8CE578-8A3D-4F1C-9935-896185C32DD3"), listed));
    REQUIRE(ustringToGuid(UString("7A9354D9-0468-444A-81CE-0BF617D890DF"), other));
    CHECK(str(guidDatabaseLookup(listed)) == "FFSv2 volume");
    CHECK(guidDatabaseLookup(other).isEmpty());
    CHECK(str(guidDatabaseLookup(listed)) == "FFSv2 volume");

    // The other tests run with an empty database
    initGuidDatabase(UString(""));
    CHECK(guidDatabaseLookup(listed).isEmpty());
}

TEST_CASE("the GUID database reads Windows line ends and names with a comma, and exports each name in one line")
{
    const char path[] = "databases_tests.csv";
    {
        std::ofstream file(path, std::ios::binary | std::ios::trunc);
        file << "8C8CE578-8A3D-4F1C-9935-896185C32DD3,FFSv2 volume\r\n"
                "7A9354D9-0468-444A-81CE-0BF617D890DF,Second, with a comma\r\n";
    }
    UINT32 entries = 0;
    initGuidDatabase(path, &entries);
    CHECK(entries == 2);
    EFI_GUID first = { };
    EFI_GUID second = { };
    REQUIRE(ustringToGuid(UString("8C8CE578-8A3D-4F1C-9935-896185C32DD3"), first));
    REQUIRE(ustringToGuid(UString("7A9354D9-0468-444A-81CE-0BF617D890DF"), second));
    CHECK(str(guidDatabaseLookup(first)) == "FFSv2 volume");
    CHECK(str(guidDatabaseLookup(second)) == "Second, with a comma");

    // A name from an image can have a line end, behind which another GUID would get a name
    GuidDatabase exported;
    exported[first] = UString("First\n7A9354D9-0468-444A-81CE-0BF617D890DF,Forged");
    REQUIRE(guidDatabaseExportToFile(path, exported) == U_SUCCESS);
    initGuidDatabase(path, &entries);
    std::remove(path);
    CHECK(entries == 1);
    CHECK(str(guidDatabaseLookup(first)) == "First?7A9354D9-0468-444A-81CE-0BF617D890DF,Forged");
    CHECK(guidDatabaseLookup(second).isEmpty());
    initGuidDatabase(UString(""));
}
}
