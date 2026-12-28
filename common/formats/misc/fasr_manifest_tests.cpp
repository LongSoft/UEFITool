/* fasr_manifest_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of FASR manifests.
 */

#include <string>
#include <utility>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../crypto/sha2.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../records.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../../utility.h"
#include "../uefi/uefi_file.h"
#include "fasr_manifest.h"

namespace {

TEST_SUITE_BEGIN("fasr_manifest");

// A PCR value extended by a SHA-256 hash
static std::string extendSha256(const std::string & pcr, const std::string & hash)
{
    const std::string both = pcr + hash;
    std::string value(SHA256_HASH_SIZE, '\0');
    sha256(both.data(), (unsigned long)both.size(), &value[0]);
    return value;
}

// A TCG_PCR_EVENT2 with one SHA-256 hash
static std::string tcgEvent(const UINT32 pcr, const UINT32 type, const std::string & hash,
                            const std::string & data)
{
    std::string event(14, '\0');
    put(event, 0, pcr, 4);
    put(event, 4, type, 4);
    put(event, 8, 1, 4);
    put(event, 12, TCG_HASH_ALGORITHM_ID_SHA256, 2);
    std::string size(4, '\0');
    put(size, 0, data.size(), 4);
    return event + hash + size + data;
}

static std::string sha256Bytes(const std::string & data)
{
    std::string hash(SHA256_HASH_SIZE, '\0');
    sha256(data.data(), (unsigned long)data.size(), &hash[0]);
    return hash;
}

// A FASR manifest whose events start PCR0 at locality 3 and extend it by a version, the volumes and a separator,
// and extend PCR2 by a separator. It holds the PCR values they give, with PCR2's first byte changed when badPcr2
// is set
static std::string fasrManifest(const bool badPcr2, const std::vector<std::string> & volumes = { })
{
    const std::string separatorData(4, '\0');
    const std::string separator = sha256Bytes(separatorData);
    const std::string version(SHA256_HASH_SIZE, '\x11');
    std::string pcr0 = extendSha256(std::string(31, '\0') + '\x03', version);
    std::string volumeEvents;
    for (size_t i = 0; i < volumes.size(); i++) {
        const std::string hash = sha256Bytes(volumes[i]);
        const std::string name = "Volume " + std::to_string(i) + std::string(1, '\0');
        volumeEvents += tcgEvent(0, TCG_EV_EFI_PLATFORM_FIRMWARE_BLOB, hash, name);
        pcr0 = extendSha256(pcr0, hash);
    }
    pcr0 = extendSha256(pcr0, separator);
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
        + volumeEvents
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
    put(header, 0x28, 4 + volumes.size(), 4);
    put(header, 0x2C, header.size() + pcrs.size(), 4);
    std::string signatureSize(4, '\0');
    put(signatureSize, 0, 8, 4);
    return header + pcrs + events + signatureSize + std::string(8, '\x30');
}

// The value of the signature of fasrManifest(false), with the hash and the test key of pkcs7TestSignature(false)
static const char* const MANIFEST_SIGNATURE =
    "BDF10857590D3CD83D87AB278CEF26856F92FEEB056044738BD71BE085FCAEE6459D921D613A8864DBBA4D8C5FC25D461A0165C7"
    "01B072B7E87A5C4381FACD97D716A5C0C122FC7A9B12BC605FF9620D0BEE5E67A59D0CFD9F19EFF042939E94047ADCEC7C17183E"
    "98D934B216EBBFE05D5AA944F52196541665036653D39869751268244713354F16319370C9E974336A747A56B96B67BDD4B2BAEC"
    "F58FC1AABE58478F2CA788813A787848541D309A033CC2146271B983A7AC920AE124C474DB2B6D18D97B6D32E9D4102701C14D5B"
    "F461BF3C6EC63560EAEBEC2945412731442076410C653E5533F631D4BD33F9E7DB8F64775E1B7813BD94AA84635BD8C1";

TEST_CASE("The signature of a FASR manifest covers all in front of it, and a wrong one is an error")
{
    const std::string manifest = fasrManifest(false);
    const std::string value = bytesOfHex(MANIFEST_SIGNATURE);
    std::string signature = pkcs7TestSignature(false);
    signature.replace(signature.size() - value.size(), value.size(), value);
    std::string whole = manifest.substr(0, manifest.size() - 12) + std::string(4, '\0') + signature;
    put(whole, manifest.size() - 12, signature.size(), 4);
    for (int isChanged = 0; isChanged < 2; isChanged++) {
        CAPTURE(isChanged);
        if (isChanged)
            whole[0x12]++; // The second of the build time
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(componentImage(whole)) == U_SUCCESS);
        const UModelIndex item = firstItem(model, Types::FasrManifest);
        REQUIRE(item.isValid());
        const char* result = isChanged ? "\nSignature: invalid" : "\nSignature: valid";
        CHECK(str(model.info(item)).find(result) != std::string::npos);
        const std::string text =
            str(usprintf("Signature of the FASR manifest at %Xh is invalid", model.base(item)));
        CHECK(countMessages(parser, text, item) == (size_t)isChanged);
        CHECK(commonResult(model, IntegrityMechanisms::FasrSignature) == integrityResultOf(!isChanged));
        if (isChanged)
            CHECK(messageLevel(parser, text) == MessageLevels::Error);
    }
}

// A volume ending at 4 GB with the data at 60h and an OEM entry of the FIT that leads there
static UByteArray fasrImage(const std::string & data)
{
    std::vector<std::string> files(1, ffsFile(0x47, EFI_FV_FILETYPE_RAW, data));
    const size_t fitOffset = 0x48 + ((files[0].size() + 7) & ~(size_t)7) + 0x18;
    const std::vector<std::pair<UINT64, UINT8>> entries(1, std::make_pair(topAddress(0x10000, 0x60), (UINT8)0x49));
    files.push_back(ffsFile(0x46, EFI_FV_FILETYPE_RAW, fitTable(entries)));
    return toBytes(topVolume(files, topAddress(0x10000, fitOffset)));
}

TEST_CASE("A FASR manifest in a raw area is an item, whether or not a FIT lists it")
{
    const std::string manifest = fasrManifest(false);
    const UByteArray image = componentImage(manifest);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    REQUIRE(countItems(model, Types::FasrManifest) == 1);
    const UModelIndex item = firstItem(model, Types::FasrManifest);
    CHECK(model.name(item) == UString("FASR manifest"));
    CHECK(model.text(item).isEmpty());
    CHECK(model.header(item).size() == (int)sizeof(FASR_MANIFEST_HEADER));
    CHECK(model.full(item) == toBytes(manifest));
    CHECK(str(model.info(item))
              .find("\nVersion: 100h\nBuild time: 2024-08-16 00:37:32\nEvent count: 4\nPCR count: 2\n"
                    "PCR values: valid\nSignature size: 8h\nSignature: not verified, ")
          != std::string::npos);
    // The test signature is none that can be read, so nothing tells its hash algorithm
    const UINT32 signatureOffset = (UINT32)manifest.size() - 12;
    CHECK(ownProtections(model, item)
          == str(usprintf("other signature not verified 0h+%Xh own %Xh+Ch\n", signatureOffset, signatureOffset)));
    CHECK(model.coverage(item) == ItemCoverage::Full);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("A FIT entry at FASR manifests is named after them, and their PCR values are compared")
{
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(fasrImage(fasrManifest(false) + fasrManifest(true))) == U_SUCCESS);
    CHECK(model.name(fitEntry(model, 1)) == UString("FASR manifest"));
    CHECK(fitEntryInfo(model, 1).find("\nType: 49h\n") != std::string::npos);
    CHECK(fitEntryInfo(model, 1).find("\nLocal offset: 00000000h\nManifests: 2\n") != std::string::npos);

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
    CHECK_FALSE(hasMessage(parser, "PCR0 of the FASR manifest at"));
    // Each manifest has its own result, and the message leads to the one it is about
    const UModelIndex first = fitTarget(model, 1);
    const UModelIndex second = model.index(first.row() + 1, 0, first.parent());
    CHECK(model.type(first) == Types::FasrManifest);
    CHECK(str(model.info(first)).find("\nPCR values: valid\n") != std::string::npos);
    CHECK(model.type(second) == Types::FasrManifest);
    CHECK(str(model.info(second)).find("\nPCR values: invalid\n") != std::string::npos);
    const int position = messagePosition(parser, FasrMessages::PcrValueDiffers);
    REQUIRE(position >= 0);
    CHECK((parser.getMessages()[position].index == second));
}

TEST_CASE("A damaged FASR manifest is an error, and those in front of it are shown")
{
    // The places of the fields in a manifest with two PCR values and four events
    const size_t signatureOffset = 0x1C;
    const size_t pcrCount = 0x20;
    const size_t eventCount = 0x28;
    const size_t firstPcrValue = sizeof(FASR_MANIFEST_HEADER);
    const size_t firstEvent = firstPcrValue + 2 * sizeof(FASR_PCR_VALUE);
    const struct {
        size_t field;
        UINT32 value;
        const char* message;
        int items; // A manifest whose size is known is one, whatever its lists hold
    } cases[] = {
        { signatureOffset, 0x10, "FASR manifest at", 1 },
        { signatureOffset, 0xFFFFFFF0, "FASR manifest at", 1 },
        { eventCount, 5, "Event 4 of the FASR manifest at", 2 },
        { firstEvent + 8, 2, "Event 0 of the FASR manifest at", 2 },
        { firstEvent + sizeof(FASR_EVENT_HEADER) + SHA256_HASH_SIZE, 0xFFFFFFF0, "Event 0 of the FASR manifest at",
          2 },
        { pcrCount, 0x10000, "PCR value", 2 },
        { firstPcrValue + 4, 2, "PCR value 0 of the FASR manifest at", 2 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string damaged = fasrManifest(false);
        put(damaged, cases[i].field, cases[i].value, 4);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(fasrImage(fasrManifest(false) + damaged)) == U_SUCCESS);
        CHECK(messageLevel(parser, cases[i].message) == MessageLevels::Error);
        const std::string manifests = "\nManifests: " + std::to_string(cases[i].items) + "\n";
        CHECK(fitEntryInfo(model, 1).find(manifests) != std::string::npos);
        REQUIRE(countItems(model, Types::FasrManifest) == cases[i].items);
        if (cases[i].items == 2) {
            const UModelIndex first = fitTarget(model, 1);
            const std::string second = str(model.info(model.index(first.row() + 1, 0, first.parent())));
            CHECK(second.find("\nPCR values: not verified, the manifest is damaged\n") != std::string::npos);
        }
        const std::string info = str(parser.getSecurityInfo());
        CHECK(info.find("FASR manifest found at") == info.rfind("FASR manifest found at"));
    }
}

TEST_CASE("The volumes that a FASR manifest measures are found by their hashes")
{
    const std::string first = ffsVolume({ ffsFile(0x51, EFI_FV_FILETYPE_RAW, std::string(0x100, '1')) }, 0x1000);
    const std::string second = ffsVolume({ ffsFile(0x52, EFI_FV_FILETYPE_RAW, std::string(0x100, '2')) }, 0x1000);
    std::string changed = second;
    changed[0x100] = 'x';
    std::string manifest = fasrManifest(false, { first, second });
    const size_t manifestPlace = 3 * first.size();
    const struct {
        std::string volumes;
        const char* result;
        std::vector<UINT32> bases; // Of the volumes found, in the order of the events
        const char* message;
    } cases[] = {
        { second + first + second, "valid", { 0x1000, 0, 0x2000 }, NULL },
        { second + first + changed, "valid", { 0x1000, 0 }, NULL }, // One copy is enough
        { changed + first + changed,
          "invalid",
          { 0x1000 },
          "Event 3 of the FASR manifest at 3000h (Volume 1) measures no volume of the image" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = toBytes(cases[i].volumes + manifest);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const UModelIndex item = firstItem(model, Types::FasrManifest);
        REQUIRE(item.isValid());
        CHECK(model.base(item) == manifestPlace);
        CHECK((str(model.info(item)) + "\n").find("\nMeasured volumes: " + std::string(cases[i].result) + "\n")
              != std::string::npos);
        const size_t messageCount = cases[i].message != NULL ? 1 : 0;
        CHECK(countMessages(parser, "measures no volume", item) == messageCount);
        if (cases[i].message != NULL)
            CHECK(messageLevel(parser, cases[i].message) == MessageLevels::Warning);

        const std::vector<INTEGRITY_RECORD> integrity = integrityOf(model, item);
        std::vector<UINT32> bases;
        size_t unplaced = 0;
        for (size_t k = 0; k < integrity.size(); k++) {
            if (integrity[k].mechanism != IntegrityMechanisms::FasrVolumeHash)
                continue;
            if (integrity[k].size == 0) {
                CHECK(integrity[k].result == IntegrityResults::Invalid);
                unplaced++;
                continue;
            }
            CHECK(integrity[k].size == first.size());
            CHECK(integrity[k].result == IntegrityResults::Valid);
            bases.push_back(integrity[k].offset);
        }
        CHECK(bases == cases[i].bases);
        CHECK(unplaced == messageCount);
    }
}

TEST_CASE("The events and PCR values of a FASR manifest are limited")
{
    // All records have an event's fixed size and no data. They would fit, but no manifest has so many
    const UINT32 events = FASR_MAX_EVENTS + 1;
    std::string list;
    for (UINT32 i = 0; i < events; i++)
        list += tcgEvent(0, TCG_EV_SEPARATOR, std::string(SHA256_HASH_SIZE, '\x11'), std::string());
    std::string header(sizeof(FASR_MANIFEST_HEADER), '\0');
    header.replace(0, 8, "_FSRCRT_");
    put(header, 0x1C, header.size() + list.size(), 4);
    put(header, 0x28, events, 4);
    put(header, 0x2C, header.size(), 4);
    FasrManifest manifest;
    const UByteArray data = toBytes(header + list + std::string(4, '\0'));
    REQUIRE(readFasrManifest(data, 0, manifest));
    CHECK(manifest.eventsEnd == FASR_LIST_TOO_BIG);
    CHECK(manifest.events.size() == FASR_MAX_EVENTS);
    CHECK(manifest.pcrValuesEnd == FASR_LIST_COMPLETE);
    CHECK(manifest.size == (UINT32)data.size());
}

TEST_SUITE_END();

}
