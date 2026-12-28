/* intel_boot_policy_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of the boot policies of Intel's Boot Guard.
 */

#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../crypto/sha2.h"
#include "../../crypto/sm3.h"
#include "../../ffsparser.h"
#include "../../messages.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../../utility.h"
#include "../uefi/uefi_file.h"
#include "../uefi/uefi_section.h"
#include "intel_boot_policy.h"

namespace {

TEST_SUITE_BEGIN("intel_boot_policy");

TEST_CASE("A boot policy in a raw area is an item, whether or not a FIT lists it")
{
    const struct {
        std::string policy;
        UINT32 headerSize;
        const char* info;
    } cases[] = {
        { bootPolicyV1(std::string(32, '\x5A'), SegmentList()), 0x10,
          "\nVersion: 10h\nBPM revision: 00h\nBP SVN: 00h\nACM SVN: 00h\nNEM data size: 0010h\n" },
        { bootPolicyV2(TCG_HASH_ALGORITHM_ID_SHA256, std::string(32, '\x5A')), 0x14,
          "\nVersion: 23h\nBPM revision: 00h\nBP SVN: 00h\nACM SVN: 00h\nNEM data size: 0000h\n" },
    };
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        const UByteArray image = componentImage(cases[i].policy);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        REQUIRE(countItems(model, Types::BootGuardBootPolicy) == 1);
        const UModelIndex item = firstItem(model, Types::BootGuardBootPolicy);
        CHECK(str(model.name(item)) == "Boot Guard boot policy");
        CHECK(model.base(item) == 0x68);
        CHECK(model.headerSize(item) == cases[i].headerSize);
        CHECK(model.fullSize(item) == cases[i].policy.size());
        // Keys, signatures and lists are for the Security tab, which tells only of a policy the FIT lists
        CHECK((str(model.info(item)) + "\n").find(cases[i].info) != std::string::npos);
        CHECK(str(model.info(item)).find("public key") == std::string::npos);
        CHECK(parser.getSecurityInfo().isEmpty());
        CHECK(parser.getPublicKeys().empty());
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("The elements of a boot policy are items in it")
{
    const SegmentList segments(2, std::make_pair(0xFFFF0000U, 0x10U));
    const std::string policyV1 = bootPolicyV1(std::string(32, '\x5A'), segments);
    const std::string txt = std::string("__TXTS__\x22\0\x10\0\0\0\0\0", 16);
    const std::string other = std::string("__WXYZ__\x30\0\x0E\0\x01\x02", 14);
    const std::string policyV2 = bootPolicyV2(TCG_HASH_ALGORITHM_ID_SHA256, std::string(32, '\x5A'), HashList(),
                                              segments, txt + other + pmdaElement("TAG1", 0xFFFF0000, 0x10));
    struct Element {
        const char* name;
        const char* info;
    };
    const Element elementsV1[] = {
        { "IBB element", "Structure ID: __IBBS__\nVersion: 01h\nFlags: 00000000h\nIBB segment count: 2\n" },
        { "Key signature",
          "Structure ID: __PMSG__\nVersion: 10h\nKey algorithm: RSA\nKey size: 2048 bits\n"
          "Signature scheme: 0014h\nHash algorithm: SHA256\n" },
    };
    const Element elementsV2[] = {
        { "IBB element", "Structure ID: __IBBS__\nVersion: 20h\nSet number: 00h\nFlags: 00000000h\n" },
        { "TXT element", "Structure ID: __TXTS__\nVersion: 22h\n" },
        { "Unknown element", "Structure ID: __WXYZ__\nVersion: 30h\n" },
        { "Platform manufacturer data element", "Structure ID: __PMDA__\nVersion: 20h\n" },
        { "Key signature",
          "Structure ID: __PMSG__\nVersion: 20h\nKey algorithm: RSA\nKey size: 2048 bits\n"
          "Signature scheme: 0014h\nHash algorithm: SHA256\n" },
    };
    const struct {
        std::string policy;
        const Element* elements;
        int count;
    } cases[] = { { policyV1, elementsV1, 2 }, { policyV2, elementsV2, 5 } };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = componentImage(cases[i].policy);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        REQUIRE(countItems(model, Types::BootGuardBootPolicy) == 1);
        const UModelIndex policy = firstItem(model, Types::BootGuardBootPolicy);
        CHECK(model.fullSize(policy) == cases[i].policy.size());
        REQUIRE(model.rowCount(policy) == cases[i].count);
        for (int j = 0; j < cases[i].count; j++) {
            CAPTURE(j);
            const UModelIndex element = model.index(j, 0, policy);
            CHECK(model.type(element) == Types::BootPolicyElement);
            CHECK(str(model.name(element)) == cases[i].elements[j].name);
            CHECK(model.text(element).isEmpty());
            CHECK((str(model.info(element)) + "\n").find(cases[i].elements[j].info) != std::string::npos);
        }
    }
}

// A TXT element with its fields, and what follows them
static std::string txtElement(const UINT32 flags, const std::string & hashes, const UINT16 hashCount,
                              const std::string & segments, const UINT8 segmentCount)
{
    std::string element(sizeof(INTEL_BOOT_POLICY_V2_TXTS), '\0');
    element.replace(0, sizeof(UINT64), "__TXTS__");
    put(element, offsetof(INTEL_BOOT_POLICY_V2_ELEMENT_HEADER, Version), 0x21, 1);
    put(element, offsetof(INTEL_BOOT_POLICY_V2_TXTS, MinSinitSvn), 3, 1);
    put(element, offsetof(INTEL_BOOT_POLICY_V2_TXTS, Flags), flags, 4);
    put(element, offsetof(INTEL_BOOT_POLICY_V2_TXTS, PowerDownInterval), 0x3C, 2);
    put(element, offsetof(INTEL_BOOT_POLICY_V2_TXTS, PttCmosOffsets), 0x7F7E, 2);
    put(element, offsetof(INTEL_BOOT_POLICY_V2_TXTS, AcpiBaseOffset), 0x500, 2);
    put(element, offsetof(INTEL_BOOT_POLICY_V2_TXTS, PowerManagementBase), 0xFE000000, 4);
    put(element, offsetof(INTEL_BOOT_POLICY_V2_TXTS, HashesSize), 4 + hashes.size(), 2);
    put(element, offsetof(INTEL_BOOT_POLICY_V2_TXTS, HashCount), hashCount, 2);
    element += hashes + std::string(3, '\0') + std::string(1, (char)segmentCount) + segments;
    put(element, offsetof(INTEL_BOOT_POLICY_V2_ELEMENT_HEADER, TotalSize), element.size(), 2);
    return element;
}

static std::string txtElementInfo(const std::string & element)
{
    const SegmentList segments(1, std::make_pair(0xFFFF0000U, 0x10U));
    const UByteArray image = componentImage(
        bootPolicyV2(TCG_HASH_ALGORITHM_ID_SHA256, std::string(32, '\x5A'), HashList(), segments, element));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    const UModelIndex policy = firstItem(model, Types::BootGuardBootPolicy);
    REQUIRE(policy.isValid());
    REQUIRE(model.rowCount(policy) == 3);
    CHECK(str(model.name(model.index(1, 0, policy))) == "TXT element");
    return str(model.info(model.index(1, 0, policy)));
}

TEST_CASE("The info of a TXT element shows its fields")
{
    const std::string start = "Version: 21h\nSet number: 00h\nMinimum SINIT SVN: 03h\n";
    const std::string middle = "Power-down interval: 300 s\nPTT CMOS offsets: 7Eh, 7Fh\nACPI base offset: 500h\n"
                               "Power management base: FE000000h\n";
    const std::string plain = txtElementInfo(txtElement(0, "", 0, "", 0));
    CHECK(plain.find(start + "Flags: 00000000h (profile A)\n" + middle + "Hash count: 0\nSegment count: 0")
          != std::string::npos);

    std::string hash(4, '\0');
    put(hash, 0, TCG_HASH_ALGORITHM_ID_SHA256, 2);
    put(hash, 2, SHA256_HASH_SIZE, 2);
    hash += std::string(SHA256_HASH_SIZE, '\xAB');
    std::string segment(sizeof(INTEL_BOOT_POLICY_IBB_SEGMENT), '\0');
    put(segment, offsetof(INTEL_BOOT_POLICY_IBB_SEGMENT, Flags), 1, 2);
    put(segment, offsetof(INTEL_BOOT_POLICY_IBB_SEGMENT, Address), 0xFFF00000, 4);
    put(segment, offsetof(INTEL_BOOT_POLICY_IBB_SEGMENT, Size), 0x2000, 4);
    const std::string full = txtElementInfo(txtElement(0x80000321, hash, 1, segment, 1));
    CHECK(
        full.find(start
                  + "Flags: 80000321h\n  profile B\n  BIOS clears memory\n  Boot Guard shutdown as backup action\n"
                    "  static PCRs not extended by startup ACM\n  reset deletes AUX index\n"
                  + middle
                  + "Hash count: 1\nSHA256 hash: ABABAB")
        != std::string::npos);
    CHECK(full.find("\nSegment count: 1\nSegment flags: 0001h, address: FFF00000h, size: 2000h")
          != std::string::npos);
}

TEST_CASE("The values of a TXT element without a name are shown as numbers")
{
    CHECK(txtElementInfo(txtElement(0x0000047F, "", 0, "", 0))
              .find("\nFlags: 0000047Fh\n  profile 1Fh\n  memory clearing 3h\n  unknown 400h\n")
          != std::string::npos);
    CHECK(txtElementInfo(txtElement(0x000000C2, "", 0, "", 0))
              .find("\nFlags: 000000C2h\n  profile C\n  startup ACM clears memory\n"
                    "  memory power-down as backup action\n")
          != std::string::npos);
    CHECK(txtElementInfo(txtElement(0x00000180, "", 0, "", 0))
              .find("\nFlags: 00000180h (profile A, backup action 3h)\n")
          != std::string::npos);
}

TEST_CASE("Of a TXT element whose lists don't fit in it only the version is shown")
{
    const std::string right = txtElement(0, "", 0, "", 0);
    std::string longer = right + "1234";
    put(longer, offsetof(INTEL_BOOT_POLICY_V2_ELEMENT_HEADER, TotalSize), longer.size(), 2);
    std::string wrongSize = right;
    put(wrongSize, offsetof(INTEL_BOOT_POLICY_V2_TXTS, HashesSize), 5, 2);
    const std::string elements[] = { txtElement(0, "", 1, "", 0), txtElement(0, "", 0, "", 1), longer, wrongSize };
    for (size_t i = 0; i < sizeof(elements) / sizeof(elements[0]); i++) {
        CAPTURE(i);
        CHECK(txtElementInfo(elements[i]).find("Set number") == std::string::npos);
    }
}

static std::string hashWithHeader(const UINT16 algorithm, const std::string & hash)
{
    std::string header(4, '\0');
    put(header, 0, algorithm, 2);
    put(header, 2, hash.size(), 2);
    return header + hash;
}

typedef std::vector<std::string> EntryList;

// An entry of a PMDA element of version 1 for a range of 10h bytes. A header in front of the hash belongs to it
static std::string pmdaEntryV1(const std::string & hash)
{
    std::string entry(sizeof(INTEL_BOOT_POLICY_PMDA_ENTRY), '\0');
    put(entry, 0, topAddress(0x10000, 0x60), 4);
    put(entry, 4, 0x10, 4);
    return entry + hash;
}

static std::string pmdaElementV1(const UINT32 version, const EntryList & entries)
{
    std::string element = std::string("__PMDA__\x10") + std::string(sizeof(INTEL_BOOT_POLICY_PMDA), '\0');
    for (size_t i = 0; i < entries.size(); i++)
        element += entries[i];
    const size_t header = sizeof(INTEL_BOOT_POLICY_V1_ELEMENT_HEADER);
    put(element, header, element.size() - header - sizeof(UINT16), 2);
    put(element, header + offsetof(INTEL_BOOT_POLICY_PMDA, Version), version, 4);
    put(element, header + offsetof(INTEL_BOOT_POLICY_PMDA, EntryCount), entries.size(), 4);
    return element;
}

// The same with one range, whose hash of 32 bytes has no header
static std::string pmdaElementV1()
{
    return pmdaElementV1(INTEL_BOOT_POLICY_PMDA_V1, EntryList(1, pmdaEntryV1(std::string(32, '\x5A'))));
}

// A policy of version 1 with another element in front of its key signature
static std::string withElementV1(const std::string & element)
{
    std::string policy = bootPolicyV1(std::string(32, '\x5A'), SegmentList(1, std::make_pair(0xFFFF0000U, 0x10U)));
    policy.insert(policy.find("__PMSG__"), element);
    return policy;
}

static UByteArray policyImage(const std::string & policy)
{
    return manifestImage(std::vector<std::string>(1, policy), std::vector<size_t>(1, 0));
}

TEST_CASE("The Security tab shows the ranges of the platform manufacturer")
{
    const std::string address = str(usprintf("%08Xh", topAddress(0x10000, 0x60)));
    const std::string range = "Address: " + address + ", Size: 00000010h\n";
    std::string hash;
    for (int i = 0; i < 32; i++)
        hash += "5A";
    const std::string tagged = pmdaElement("TAG1", topAddress(0x10000, 0x60), 0x10);
    const std::string noHash = std::string(32, '\x5A');
    // Lists give each range twice, with the shorter hash first
    const std::string sha1 = hashWithHeader(TCG_HASH_ALGORITHM_ID_SHA1, std::string(SHA1_HASH_SIZE, '\x5A'));
    EntryList twoHashes(1, pmdaEntryV1(sha1));
    twoHashes.push_back(pmdaEntryV1(hashWithHeader(TCG_HASH_ALGORITHM_ID_SHA256, noHash)));
    const std::string sha256Line = "SHA256: " + hash + "\n";
    const std::string sha1Line = "SHA1: " + hash.substr(0, 2 * SHA1_HASH_SIZE) + "\n";
    const struct {
        std::string policy;
        const char* count;
        std::string lines;
    } cases[] = {
        { withElementV1(pmdaElementV1()), "00000001h", range + sha256Line },
        { withElementV1(pmdaElementV1(INTEL_BOOT_POLICY_PMDA_V2, twoHashes)), "00000002h",
          range + sha1Line + range + sha256Line },
        { bootPolicyV2(TCG_HASH_ALGORITHM_ID_SHA256, noHash, HashList(), SegmentList(), tagged), "00000001h",
          "Entry ID: 'TAG1', Version: 0001h, " + range + sha256Line },
    };
    for (size_t i = 0; i < 3; i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(policyImage(cases[i].policy)) == U_SUCCESS);
        const std::string count = cases[i].count;
        const std::string expected = "\nEntry count: " + count + "\nPMDA entries:\n" + cases[i].lines;
        const std::string security = str(parser.getSecurityInfo());
        CHECK(security.find(expected) != std::string::npos);
        CHECK(security.find("Intel Boot Guard Boot Policy Manifest found at base ") != std::string::npos);
        CHECK_FALSE(hasMessage(parser, "Unable to parse Boot Policy"));
    }
}

TEST_CASE("The hash of a range of the platform manufacturer is checked, and a wrong one is an error")
{
    // What the image has at the range
    const UByteArray range(0x10, 'x');
    for (int isWrong = 0; isWrong < 2; isWrong++) {
        CAPTURE(isWrong);
        std::string hash = byteString(hashOf(TCG_HASH_ALGORITHM_ID_SHA256, range));
        hash[0] ^= (char)isWrong;
        const EntryList entries(1, pmdaEntryV1(hash));
        const UByteArray image = policyImage(withElementV1(pmdaElementV1(INTEL_BOOT_POLICY_PMDA_V1, entries)));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(itemsWithMessage(parser, ProtectedRangeMessages::MicrosoftHashInvalid)
              == std::vector<UModelIndex>((size_t)isWrong, model.findByBase(0x60)));
        CHECK(hasMessage(parser, "Microsoft PMDA protected range [60h:70h] hash mismatch") == (isWrong != 0));
        const std::vector<INTEGRITY_RECORD> records =
            integrityOf(model, firstItem(model, Types::BootGuardBootPolicy), IntegrityMechanisms::MicrosoftPmda);
        REQUIRE(records.size() == 1);
        CHECK(records[0].offset == 0x60);
        CHECK(records[0].size == 0x10);
        CHECK(records[0].result == integrityResultOf(!isWrong));
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

// A part of the platform configuration data
static std::string pcdPart(const std::string & signature, const UINT8 version, const std::string & data)
{
    std::string header = signature + std::string(4, '\0');
    header[8] = (char)version;
    put(header, 10, data.size(), 2);
    return header + data;
}

static std::string pcdElement(const std::string & parts)
{
    std::string header = std::string("__PCDS__") + std::string(8, '\0');
    header[8] = 0x30;
    put(header, 10, header.size() + parts.size(), 2);
    return header + parts;
}

// The settings for the FSP, then the range of the 16 bytes that the segments of other tests have, with hashes
static std::string bsisPart(const std::string & hashes)
{
    std::string range(12, '\0');
    put(range, 4, topAddress(0x10000, 0x60), 4);
    put(range, 8, 0x10, 4);
    return pcdPart("__BSIS__", 0x20, std::string(0x135, '\x11') + range + hashes);
}

static std::string policyWithPcd(const std::string & parts)
{
    return bootPolicyV2(TCG_HASH_ALGORITHM_ID_SHA256, std::string(32, '\x5A'), HashList(), SegmentList(),
                        pcdElement(parts));
}

TEST_CASE("The range of the platform configuration data is verified with each of its hashes")
{
    // The image is the same for all hashes, as they lie behind the range
    const UByteArray pattern = policyImage(policyWithPcd(bsisPart(std::string(4 + 20 + 4 + 32, '\0'))));
    const UINT32 offset = (UINT32)pattern.size() - 0x10000 + 0x60;
    const UByteArray covered = pattern.mid((int)offset, 0x10);
    const std::string sha1 = byteString(hashOf(TCG_HASH_ALGORITHM_ID_SHA1, covered));
    const std::string sha256 = byteString(hashOf(TCG_HASH_ALGORITHM_ID_SHA256, covered));
    const std::string wrong(32, '\x5A');
    const std::string cutOff = hashWithHeader(TCG_HASH_ALGORITHM_ID_SM3, wrong).substr(0, 4);
    const struct {
        std::string hashes;
        size_t records;
        UINT8 lastResult;
        size_t mismatches;
        size_t unknown;
    } cases[] = {
        { hashWithHeader(TCG_HASH_ALGORITHM_ID_SHA1, sha1) + hashWithHeader(TCG_HASH_ALGORITHM_ID_SHA256, sha256),
          2, IntegrityResults::Valid, 0, 0 },
        { hashWithHeader(TCG_HASH_ALGORITHM_ID_SHA256, sha256) + cutOff, 1, IntegrityResults::Valid, 0, 0 },
        { hashWithHeader(TCG_HASH_ALGORITHM_ID_SHA1, sha1) + hashWithHeader(TCG_HASH_ALGORITHM_ID_SHA256, wrong),
          2, IntegrityResults::Invalid, 1, 0 },
        { hashWithHeader(0x7777, wrong), 1, IntegrityResults::NotVerified, 0, 1 },
        // A hash that isn't set protects nothing
        { hashWithHeader(TCG_HASH_ALGORITHM_ID_SHA256, std::string(32, '\0')), 0, 0, 0, 0 },
        { std::string(), 0, 0, 0, 0 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = policyImage(policyWithPcd(bsisPart(cases[i].hashes)));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        const UModelIndex policy = firstItem(model, Types::BootGuardBootPolicy);
        const std::vector<INTEGRITY_RECORD> records =
            integrityOf(model, policy, IntegrityMechanisms::BootGuardBsis);
        REQUIRE(records.size() == cases[i].records);
        if (!records.empty()) {
            CHECK(records.back().offset == (UINT32)image.size() - 0x10000 + 0x60);
            CHECK(records.back().size == 0x10);
            CHECK(records.back().result == cases[i].lastResult);
        }
        CHECK(messageCount(parser, "Boot Guard BSIS protected range") == cases[i].mismatches + cases[i].unknown);
        CHECK(messageCount(parser, "hash mismatch, opened image may refuse to boot") == cases[i].mismatches);
        CHECK(messageCount(parser, "uses unknown hash algorithm 7777h") == cases[i].unknown);
        const bool isShown = str(parser.getSecurityInfo()).find("Hashed range: ") != std::string::npos;
        CHECK(isShown == !cases[i].hashes.empty());
    }
}

TEST_CASE("Platform configuration data has one range with at most four hashes")
{
    const std::string hash = hashWithHeader(TCG_HASH_ALGORITHM_ID_SHA256, std::string(32, '\x5A'));
    const std::string one = bsisPart(hash);
    const std::string five = bsisPart(hash + hash + hash + hash + hash);
    std::string noSize = one;
    put(noSize, noSize.size() - hash.size() - 4, 0, 4);
    std::string noAddress = one;
    put(noAddress, noAddress.size() - hash.size() - 8, 0xFFFFFFFF, 4);
    std::string outside = one;
    put(outside, outside.size() - hash.size() - 8, 0x80000000, 4);
    const struct {
        std::string parts;
        size_t records;
        size_t outside;
    } cases[] = { { one, 1, 0 },    { five, 4, 0 },      { one + one, 1, 0 },
                  { noSize, 0, 0 }, { noAddress, 0, 0 }, { outside, 0, 1 } };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(policyImage(policyWithPcd(cases[i].parts))) == U_SUCCESS);
        const UModelIndex policy = firstItem(model, Types::BootGuardBootPolicy);
        CHECK(integrityOf(model, policy, IntegrityMechanisms::BootGuardBsis).size() == cases[i].records);
        CHECK(messageCount(parser, "Boot Guard BSIS protected range") == cases[i].records + cases[i].outside);
        CHECK(messageCount(parser, "is outside of the opened image") == cases[i].outside);
    }
}

TEST_CASE("The info of platform configuration data names its parts and the hashed range")
{
    const std::string range = str(usprintf("%08Xh, 10h bytes", topAddress(0x10000, 0x60)));
    const std::string hash = hashWithHeader(TCG_HASH_ALGORITHM_ID_SHA256, std::string(32, '\x5A'));
    const std::string first = pcdPart("__PDRS__", 0x20, std::string(8, '\x22'));
    std::string otherVersion = bsisPart(hash);
    otherVersion[8] = 0x10;
    const struct {
        std::string parts;
        std::string info;
    } cases[] = {
        { first + bsisPart(hash), "Version: 30h\nParts: PDRS, BSIS\nHashed range: " + range },
        { first + bsisPart(std::string()), "Version: 30h\nParts: PDRS, BSIS\n" },
        { first + otherVersion, "Version: 30h\nParts: PDRS, BSIS\n" },
        // What isn't a part ends the list
        { first + std::string(12, '\0') + bsisPart(hash), "Version: 30h\nParts: PDRS\n" },
        { first + pcdPart("__ABCDEF", 0x20, hash), "Version: 30h\nParts: PDRS\n" },
        { first + pcdPart("ABCDEF__", 0x20, hash), "Version: 30h\nParts: PDRS\n" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(componentImage(policyWithPcd(cases[i].parts))) == U_SUCCESS);
        const UModelIndex element = model.index(1, 0, firstItem(model, Types::BootGuardBootPolicy));
        REQUIRE(str(model.name(element)) == "Platform configuration data element");
        const std::string info = str(model.info(element)) + "\n";
        const size_t found = info.find(cases[i].info);
        REQUIRE(found != std::string::npos);
        CHECK((info.find("Hashed range") != std::string::npos) == (i == 0));
    }
}

TEST_CASE("A boot policy without IBB hashes or segments is an error")
{
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(policyImage(bootPolicyV2(TCG_HASH_ALGORITHM_ID_SHA256, std::string()))) == U_SUCCESS);
    CHECK(messageLevel(parser, "Boot Policy without IBB hashes") == MessageLevels::Error);
    CHECK(messageLevel(parser, "Boot Policy without IBB segments") == MessageLevels::Error);
    const std::string info = str(parser.getSecurityInfo());
    CHECK(info.find("\nPost-IBB hash: N/A\n") != std::string::npos);
    CHECK(info.find("\nIBB hashes: N/A\nIBB segments: N/A\n") != std::string::npos);

    TreeModel modelV1;
    FfsParser parserV1(&modelV1);
    REQUIRE(parserV1.parse(policyImage(bootPolicyV1(std::string(32, '\x5A'), SegmentList()))) == U_SUCCESS);
    CHECK(messageLevel(parserV1, "Boot Policy without IBB segments") == MessageLevels::Error);
    CHECK_FALSE(hasMessage(parserV1, "Boot Policy without IBB hashes"));
}

// Policies of both versions that are damaged where the chain of elements or the key signature is concerned
static std::vector<std::string> damagedPolicies()
{
    std::vector<std::string> damaged;
    const std::string signature = keySignatureV2();
    const std::string policies[] = { withElementV1(pmdaElementV1()),
                                     bootPolicyV2(TCG_HASH_ALGORITHM_ID_SHA256, std::string(32, '\x5A')) };
    for (size_t i = 0; i < 2; i++) {
        const size_t key = policies[i].size() - signature.size();
        // An algorithm that isn't known, an end that is missing, and an element that isn't there
        std::string changed = policies[i];
        put(changed, key + 1, 2, 2);
        damaged.push_back(changed);
        damaged.push_back(policies[i].substr(0, policies[i].size() - 0x20));
        changed = policies[i];
        changed[changed.find("__PMSG__") + 2] = 'X';
        damaged.push_back(changed);
    }
    // A PMDA element that states one byte more than it has
    std::string changed = policies[0];
    const size_t totalSize = changed.find("__PMDA__") + sizeof(INTEL_BOOT_POLICY_V1_ELEMENT_HEADER);
    changed[totalSize] = (char)(changed[totalSize] + 1);
    damaged.push_back(changed);
    // The sizes of the header and of an element, and a key signature that the header places elsewhere
    const size_t offsets[] = { 10, 12, 0x14 + 10 };
    for (size_t i = 0; i < 3; i++) {
        changed = policies[1];
        changed[offsets[i]] = (char)(changed[offsets[i]] + 1);
        damaged.push_back(changed);
    }
    damaged.push_back(std::string("__ACBP__") + std::string(0x40, '\x10'));
    return damaged;
}

TEST_CASE("A damaged boot policy makes no item, and is an error where the FIT leads to it")
{
    const std::vector<std::string> damaged = damagedPolicies();
    for (size_t i = 0; i < damaged.size(); i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(componentImage(damaged[i])) == U_SUCCESS);
        CHECK(countItems(model, Types::BootGuardBootPolicy) == 0);
        CHECK_FALSE(hasMessage(parser, "Policy"));

        TreeModel listedModel;
        FfsParser listedParser(&listedModel);
        REQUIRE(listedParser.parse(policyImage(damaged[i])) == U_SUCCESS);
        CHECK(messageLevel(listedParser, "Unable to parse Boot Policy") == MessageLevels::Error);
        CHECK(listedParser.getPublicKeys().empty());
        CHECK(listedParser.getSecurityInfo().isEmpty());
    }
}

TEST_CASE("A boot policy whose lists don't fit their element is an item, and an error where the FIT leads to it")
{
    // One more segment than there are
    std::string segments = bootPolicyV2(TCG_HASH_ALGORITHM_ID_SHA256, std::string(32, '\x5A'), HashList(),
                                        SegmentList(1, std::make_pair(0xFFFF0000U, 0x10U)));
    segments[segments.find("__PMSG__") - 13] = 2;
    std::vector<std::string> policies(1, segments);
    // PMDA elements of version 1 with a version that isn't known, with too many ranges, and with too few
    const std::string right = withElementV1(pmdaElementV1());
    const size_t pmda = right.find("__PMDA__") + sizeof(INTEL_BOOT_POLICY_V1_ELEMENT_HEADER);
    const struct {
        size_t offset;
        UINT32 value;
    } changes[] = {
        { offsetof(INTEL_BOOT_POLICY_PMDA, Version), 5 },
        { offsetof(INTEL_BOOT_POLICY_PMDA, EntryCount), 0xFFFFFFFF },
        { offsetof(INTEL_BOOT_POLICY_PMDA, EntryCount), 0 },
    };
    for (size_t i = 0; i < sizeof(changes) / sizeof(changes[0]); i++) {
        std::string changed = right;
        put(changed, pmda + changes[i].offset, changes[i].value, 4);
        policies.push_back(changed);
    }
    for (size_t i = 0; i < policies.size(); i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(policyImage(policies[i])) == U_SUCCESS);
        CHECK(countItems(model, Types::BootGuardBootPolicy) == 1);
        CHECK(messageLevel(parser, "Unable to parse Boot Policy") == MessageLevels::Error);
        CHECK(parser.getSecurityInfo().isEmpty());
    }
}

// A version 2 Boot Policy whose IBB is the 16 body bytes of the data file at 60h, with their right SHA-256
// hash and the given SM3 hash
static UByteArray sm3PolicyImage(const std::string & sm3Hash)
{
    const std::string ibb(16, 'x');
    UINT8 hash[SHA256_HASH_SIZE];
    sha256(ibb.data(), (unsigned long)ibb.size(), hash);
    HashList hashes;
    hashes.push_back(std::make_pair((UINT16)TCG_HASH_ALGORITHM_ID_SHA256,
                                    std::string(reinterpret_cast<const char*>(hash), SHA256_HASH_SIZE)));
    hashes.push_back(std::make_pair((UINT16)TCG_HASH_ALGORITHM_ID_SM3, sm3Hash));
    const std::string policy = bootPolicyV2(TCG_HASH_ALGORITHM_ID_NULL, std::string(), hashes,
                                            SegmentList(1, std::make_pair(topAddress(0x10000, 0x60), 0x10u)));
    return manifestImage(std::vector<std::string>(1, policy), std::vector<size_t>(1, 0));
}

// The results of the IBB integrity records of the Boot Policy
static std::vector<UINT8> ibbResults(const TreeModel & model)
{
    const std::vector<INTEGRITY_RECORD> integrity =
        integrityOf(model, firstItem(model, Types::BootGuardBootPolicy));
    std::vector<UINT8> results;
    for (size_t i = 0; i < integrity.size(); i++) {
        if (integrity[i].mechanism == IntegrityMechanisms::BootGuardIbb)
            results.push_back(integrity[i].result);
    }
    return results;
}

TEST_CASE("An SM3 IBB hash of four zero bytes is a placeholder the other hashes overrule")
{
    const UINT8 zeros[4] = { };
    UINT8 placeholder[SM3_HASH_SIZE];
    sm3(zeros, sizeof(zeros), placeholder);
    const UByteArray image =
        sm3PolicyImage(std::string(reinterpret_cast<const char*>(placeholder), SM3_HASH_SIZE));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ibbResults(model) == std::vector<UINT8>(1, IntegrityResults::Valid));
    CHECK_FALSE(hasMessage(parser, "Boot Guard IBB SM3 hash mismatch"));
    CHECK(parser.getSecurityInfo().contains("SM3: AFCC870F"));
    CHECK(parser.getSecurityInfo().contains(", a placeholder, not verified"));

    // Any other wrong SM3 hash is a mismatch
    TreeModel otherModel;
    FfsParser otherParser(&otherModel);
    REQUIRE(otherParser.parse(sm3PolicyImage(std::string(SM3_HASH_SIZE, 'Z'))) == U_SUCCESS);
    CHECK(ibbResults(otherModel) == std::vector<UINT8>(1, IntegrityResults::Invalid));
    CHECK(hasMessage(otherParser, "Boot Guard IBB SM3 hash mismatch"));
}

TEST_CASE("A version 2 post-IBB hash of no data protects no range")
{
    UINT8 empty[SHA384_HASH_SIZE];
    const UINT8 none = 0;
    sha384(&none, 0, empty);
    const std::string noData(reinterpret_cast<const char*>(empty), SHA384_HASH_SIZE);
    const UByteArray image =
        manifestImage(std::vector<std::string>(1, bootPolicyV2(TCG_HASH_ALGORITHM_ID_SHA384, noData)),
                      std::vector<size_t>(1, 0));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(parser.getSecurityInfo().contains("Post-IBB hash (SHA384): 38B060A7"));
    CHECK(parser.getSecurityInfo().contains("the hash of no data, no post-IBB range"));
    CHECK_FALSE(hasMessage(parser, "post-IBB"));
    CHECK_FALSE(hasMessage(parser, "Post-IBB"));
    CHECK(ParserInvariants(&model).verify(image).empty());

    // Any other hash stands for a range, which this image has no DXE volume to check
    const UByteArray other = manifestImage(
        std::vector<std::string>(1, bootPolicyV2(TCG_HASH_ALGORITHM_ID_SHA384, std::string(48, 'Z'))),
        std::vector<size_t>(1, 0));
    TreeModel otherModel;
    FfsParser otherParser(&otherModel);
    REQUIRE(otherParser.parse(other) == U_SUCCESS);
    CHECK(hasMessage(otherParser, "post-IBB protected range hash can't be verified"));
    CHECK(hasUnplacedHash(otherModel, firstItem(otherModel, Types::BootGuardBootPolicy),
                          IntegrityMechanisms::BootGuardPostIbb));
    CHECK(ParserInvariants(&otherModel).verify(other).empty());
}

TEST_CASE("The post-IBB hash covers the outermost volume with the DXE core, whatever GUID the core has")
{
    const std::string core =
        ffsFileWithGuid(std::string(16, '\x11'), EFI_FV_FILETYPE_DXE_CORE, ffsSection(EFI_SECTION_RAW, "core"));
    const std::string volume = ffsVolume(std::vector<std::string>(1, core), 0x1000);
    const std::string hash = byteString(hashOf(TCG_HASH_ALGORITHM_ID_SHA256, toBytes(volume)));
    const std::string policies = byteString(manifestImage(
        std::vector<std::string>(1, bootPolicyV2(TCG_HASH_ALGORITHM_ID_SHA256, hash)), std::vector<size_t>(1, 0)));
    for (int isChanged = 0; isChanged < 2; isChanged++) {
        CAPTURE(isChanged);
        std::string bytes = volume + policies;
        if (isChanged)
            bytes[0xFFF] ^= 1;
        const UByteArray image = toBytes(bytes);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(hasMessage(parser, "Post-IBB protected range [0h:1000h] hash mismatch") == (isChanged != 0));
        const UModelIndex policy = firstItem(model, Types::BootGuardBootPolicy);
        const std::vector<INTEGRITY_RECORD> records =
            integrityOf(model, policy, IntegrityMechanisms::BootGuardPostIbb);
        REQUIRE(records.size() == 1);
        CHECK(records[0].offset == 0);
        CHECK(records[0].size == 0x1000);
        CHECK(records[0].result == integrityResultOf(!isChanged));
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("A post-IBB hash that is wrong or has no volume with the DXE core is told")
{
    const std::string core = ffsFile(0x11, EFI_FV_FILETYPE_DXE_CORE, ffsSection(EFI_SECTION_RAW, "core"));
    const std::string hash(SHA256_HASH_SIZE, 'Z');
    const std::string policies = byteString(manifestImage(
        std::vector<std::string>(1, bootPolicyV2(TCG_HASH_ALGORITHM_ID_SHA256, hash)), std::vector<size_t>(1, 0)));
    const struct {
        std::string front;
        UINT32 number;
        bool isAboutImage; // Or about the volume
    } cases[] = {
        { ffsVolume({ core }, 0x1000), ProtectedRangeMessages::PostIbbHashInvalid, false },
        { hpBootBlock("$FVBBSIG", core, 0x1000), ProtectedRangeMessages::PostIbbWithoutDxeVolume, true },
        { ffsVolume({ ffsFile(0x11, EFI_FV_FILETYPE_FREEFORM, "") }, 0x1000),
          ProtectedRangeMessages::PostIbbWithoutDxeCore, true },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = toBytes(cases[i].front + policies);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex root = model.index(0, 0);
        for (size_t other = 0; other < sizeof(cases) / sizeof(cases[0]); other++) {
            const UModelIndex item = cases[i].isAboutImage ? root : model.index(0, 0, root);
            CHECK(itemsWithMessage(parser, cases[other].number)
                  == std::vector<UModelIndex>((size_t)(other == i), item));
        }
        const UModelIndex policy = firstItem(model, Types::BootGuardBootPolicy);
        CHECK(hasUnplacedHash(model, policy, IntegrityMechanisms::BootGuardPostIbb) == cases[i].isAboutImage);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("An IBB whose segments are too much to hash isn't verified")
{
    const SegmentList segments(20, std::make_pair(0xFFFF0000U, 0x10000U));
    const UByteArray image =
        manifestImage(std::vector<std::string>(1, bootPolicyV1(std::string(SHA256_HASH_SIZE, 'Z'), segments)),
                      std::vector<size_t>(1, 0));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const std::vector<INTEGRITY_RECORD> integrity = ibbRecords(model, 1);
    REQUIRE(integrity.size() == 1);
    CHECK(integrity[0].offset == 0);
    CHECK(integrity[0].size == image.size());
    CHECK(integrity[0].algorithm == TCG_HASH_ALGORITHM_ID_SHA256);
    CHECK(integrity[0].result == IntegrityResults::NotVerified);
    CHECK(messageCount(parser, "Protected ranges are too much to hash, the rest isn't verified") == 1);
    CHECK_FALSE(hasMessage(parser, "Boot Guard IBB SHA256 hash mismatch"));
    CHECK_FALSE(parser.getSecurityInfo().contains("Computed IBB hash"));
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("A segment a Boot Policy lists twice is one integrity record")
{
    // The ACM hashes the segment twice, so the hash covers its bytes twice over
    const UByteArray image =
        manifestImage(std::vector<std::string>(1, ibbPolicy(2, true)), std::vector<size_t>(1, 0));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const std::vector<INTEGRITY_RECORD> integrity = ibbRecords(model, 1);
    REQUIRE(integrity.size() == 1);
    CHECK(integrity[0].offset == 0x60);
    CHECK(integrity[0].size == 0x10);
    CHECK(integrity[0].result == IntegrityResults::Valid);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_SUITE_END();

}
