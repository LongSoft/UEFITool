/* uefi_volume_entry_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the entries in the extended header of volumes.
 */

#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffs.h"
#include "../../ffsparser.h"
#include "../../messagenumbers.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "uefi_volume_entry.h"

TEST_SUITE_BEGIN("uefi_volume_entry");

static std::string entryOf(const UINT16 type, const std::string & data)
{
    std::string entry(4, '\0');
    put(entry, 0, 4 + data.size(), 2);
    put(entry, 2, type, 2);
    return entry + data;
}

static std::string usedSizeEntry(const UINT32 usedSize)
{
    std::string data(4, '\0');
    put(data, 0, usedSize, 4);
    return entryOf(3, data);
}

static std::string nameEntry(const std::string & name)
{
    return entryOf(2, bytesOfHex("FAF17DA6E88D984EAF094BDF2EFFBC7C") + name);
}

// The extended header is in a pad file at the start of the volume, as in real ones
static UByteArray volumeWithEntries(const std::string & entries)
{
    std::string extended = std::string(16, 'V') + std::string(4, '\0') + entries;
    put(extended, 16, extended.size(), 4);
    std::vector<std::string> files;
    files.push_back(ffsFile(0xFF, EFI_FV_FILETYPE_PAD, extended));
    files.push_back(ffsFile(0x41, EFI_FV_FILETYPE_RAW, std::string(0x20, 'x')));
    std::string volume = ffsVolume(files, 0x1000);
    put(volume, 0x34, 0x60, 2);
    put(volume, 0x32, 0, 2);
    UINT16 sum = 0;
    for (size_t i = 0; i < 0x48; i += 2)
        sum = (UINT16)(sum + (UINT8)volume[i] + ((UINT8)volume[i + 1] << 8));
    put(volume, 0x32, (UINT16)(0x10000 - sum), 2);
    return toBytes(volume);
}

static bool holds(const std::string & text, const std::string & part)
{
    return text.find(part) != std::string::npos;
}

TEST_CASE("The extended header of a volume can name it and say how much of it is used")
{
    const UByteArray image = volumeWithEntries(nameEntry("FVMAIN") + usedSizeEntry(0x1234));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex volume = firstItem(model, Types::Volume);
    REQUIRE(volume.isValid());
    CHECK(str(model.text(volume)) == "FVMAIN");
    CHECK(str(model.name(volume)) == "56565656-5656-5656-5656-565656565656");
    CHECK(holds(str(model.info(volume)), "\nVolume name: FVMAIN\nUsed size: 1234h (4660)"));
    CHECK(firstItem(model, Types::File).isValid());
    CHECK(parser.getMessages().empty());
    CHECK(ParserInvariants(&model).verify(image).empty());
}

// The header of the certificate, its type, the hash, the key and the signature
static std::string signatureEntry(const char* certificateType, const std::string & key,
                                  const std::string & signature)
{
    std::string certificate(8, '\0');
    put(certificate, 4, 0x0200, 2);
    put(certificate, 6, WIN_CERT_TYPE_EFI_GUID, 2);
    certificate += bytesOfHex(certificateType) + std::string(16, '\x33') + key + signature;
    put(certificate, 0, certificate.size(), 4);
    return entryOf(2, bytesOfHex("E8899D0F5992764FA5AF0C89E34023DF") + certificate);
}

TEST_CASE("The extended header of a signed volume shows the kind of its signature")
{
    const struct {
        const char* type;
        size_t size;
        const char* name;
    } cases[] = {
        { "147471A716C677499420844712A735BF", 0x100, "RSA2048/SHA256" },
        { "45511D2F95AC064795DD05B76E0AF02C", 0x180, "RSA3072/SHA384" },
        { "8C095C45AA77E24FA920A8DC1239BBBA", 0x200, "RSA4096/SHA384" },
        { "22222222222222222222222222222222", 0x100, "unknown\n  GUID 22222222-2222-2222-2222-222222222222" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const std::string key(cases[i].size, 'K');
        const std::string signature = std::string(cases[i].size - 1, '\0') + "S";
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(volumeWithEntries(signatureEntry(cases[i].type, key, signature))) == U_SUCCESS);
        const UModelIndex volume = firstItem(model, Types::Volume);
        CHECK(str(model.text(volume)).empty());
        CHECK(holds(str(model.info(volume)),
                    std::string("\nCertificate type: ")
                        + cases[i].name
                        + "\nSignature: not verified, it isn't supported"));
        CHECK(parser.getMessages().empty());
    }
}

TEST_CASE("A volume with room for a signature or a key that is empty isn't signed")
{
    const std::string zeros(0x100, '\0');
    const struct {
        std::string key;
        std::string signature;
        const char* result;
    } cases[] = {
        { std::string(0x100, 'K'), zeros, "not set" },
        { zeros, zeros, "not set" },
        { zeros, std::string(0x100, 'S'), "not verified, the key isn't set" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const std::string entry =
            signatureEntry("147471A716C677499420844712A735BF", cases[i].key, cases[i].signature);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(volumeWithEntries(entry)) == U_SUCCESS);
        CHECK(holds(str(model.info(firstItem(model, Types::Volume))),
                    std::string("\nCertificate type: RSA2048/SHA256\nSignature: ") + cases[i].result));
    }
}

TEST_CASE("An entry of the extended header that isn't known shows its type or GUID")
{
    const std::string entries =
        entryOf(5, std::string(8, 'x')) + entryOf(2, std::string(16, '\x22') + "data") + usedSizeEntry(8);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(volumeWithEntries(entries)) == U_SUCCESS);
    const UModelIndex volume = firstItem(model, Types::Volume);
    CHECK(str(model.text(volume)).empty());
    CHECK(holds(str(model.info(volume)),
                "\nUnknown entry type: 5h\n  Entry size: Ch (12)\n"
                "Unknown entry GUID: 22222222-2222-2222-2222-222222222222\n"
                "  Entry size: 18h (24)\nUsed size: 8h (8)"));
    CHECK(parser.getMessages().empty());
}

TEST_CASE("An extended header without entries, or only with their end, adds nothing")
{
    const std::string cases[] = { std::string(), entryOf(0, std::string()), std::string(3, '\0') };
    for (size_t i = 0; i < 3; i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(volumeWithEntries(cases[i])) == U_SUCCESS);
        const std::string info = str(model.info(firstItem(model, Types::Volume)));
        CHECK(holds(info, "\nVolume GUID: 56565656-5656-5656-5656-565656565656"));
        CHECK_FALSE(holds(info, "ntry"));
        CHECK(parser.getMessages().empty());
    }
}

TEST_CASE("An entry of the extended header with a wrong size is an error, and ends the list")
{
    std::string entry = usedSizeEntry(8);
    const char* shown = "\nUsed size: 10h (16)";
    SUBCASE("Longer than the extended header")
    {
        put(entry, 0, 9, 2);
    }
    SUBCASE("Shorter than its own header")
    {
        put(entry, 0, 3, 2);
    }
    SUBCASE("No size at all, which would never end")
    {
        entry = entryOf(5, "data");
        put(entry, 0, 0, 2);
    }
    SUBCASE("Shorter than the size it holds")
    {
        entry = entryOf(3, "ab");
    }
    SUBCASE("Shorter than the certificate it holds")
    {
        entry = entryOf(2, bytesOfHex("E8899D0F5992764FA5AF0C89E34023DF") + std::string(39, '\0'));
    }
    SUBCASE("Shorter than the GUID it holds")
    {
        entry = entryOf(2, std::string(15, '\x22'));
    }
    const std::string entries = usedSizeEntry(0x10) + entry;
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(volumeWithEntries(entries)) == U_SUCCESS);
    const UModelIndex volume = firstItem(model, Types::Volume);
    const std::string info = str(model.info(volume));
    CHECK(holds(info, shown));
    CHECK_FALSE(holds(info, "Used size: 8h"));
    CHECK_FALSE(holds(info, "Unknown entry"));
    CHECK(messageLevel(parser, "Entry of the extended volume header at 7Ch has an invalid size")
          == MessageLevels::Error);
    const int position = messagePosition(parser, VolumeMessages::EntrySizeInvalid);
    REQUIRE(position >= 0);
    CHECK((parser.getMessages()[(size_t)position].index == volume));
    CHECK(firstItem(model, Types::File).isValid());
}

TEST_SUITE_END();
