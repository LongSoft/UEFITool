/* renewedhashes_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of which hashes of an image can be calculated anew, and of their new values.
 */

#include <string>
#include <vector>

#include "../../common/basetypes.h"
#include "../../common/bytereader.h"
#include "../../common/formats/uefi/uefi_file.h"
#include "../../common/records.h"
#include "../../common/renewedhashes.h"
#include "../../common/types.h"
#include "../../common/utility.h"
#include "image_helpers.h"
#include "unit_tests.h"

namespace {

TEST_SUITE_BEGIN("renewed hashes");

static const UINT32 ITEM_SIZE = 0x40;
static const UINT32 HASH_PLACE = 4; // In each item, behind its header

// An image of items with letters as their bytes, some of which hold hashes. A cover is what goes over the bytes of
// an item, or over some of them
struct HashTree {
    TreeModel model;
    UByteArray bytes;
    std::vector<UModelIndex> items;
    UINT32 groups;

    // Each of the last files ends a copy of the BIOS
    explicit HashTree(const size_t count = 8, const std::vector<size_t> & lastFiles = std::vector<size_t>())
        : groups(0)
    {
        for (size_t i = 0; i < count; i++)
            bytes += UByteArray((int)ITEM_SIZE, (char)('a' + i));
        const UModelIndex root = model.addItem(0, Types::Image, 0, UString("image"), UString(), UString(),
                                               UByteArray(), bytes, UByteArray());
        for (size_t i = 0; i < count; i++) {
            if (std::find(lastFiles.begin(), lastFiles.end(), i) != lastFiles.end()) {
                const UByteArray & guid = EFI_FFS_VOLUME_TOP_FILE_GUID;
                items.push_back(model.addItem((UINT32)(i * ITEM_SIZE), Types::File, 0, UString("file"), UString(),
                                              UString(), guid, UByteArray((int)ITEM_SIZE - guid.size(), 'v'),
                                              UByteArray(), root));
                continue;
            }
            const UByteArray item = bytes.mid((int)(i * ITEM_SIZE), (int)ITEM_SIZE);
            items.push_back(model.addItem((UINT32)(i * ITEM_SIZE), Types::Padding, 0, UString("item"), UString(),
                                          UString(), item.left((int)HASH_PLACE), item.mid((int)HASH_PLACE),
                                          UByteArray(), root));
        }
    }

    void addRange(const UModelIndex & item, const UINT8 mechanism, const UINT8 result, const UINT32 start,
                  const UINT32 size)
    {
        INTEGRITY_RECORD record = { };
        record.offset = start;
        record.size = size;
        record.group = groups;
        record.algorithm = TCG_HASH_ALGORITHM_ID_SHA256;
        record.mechanism = mechanism;
        record.result = result;
        REQUIRE(model.addRecord(item, record));
    }

    // Something over the whole of an item, whose own place isn't known
    void addCover(const size_t holder, const size_t covered, const UINT8 mechanism, const UINT8 result)
    {
        groups++;
        addRange(items[holder], mechanism, result, (UINT32)covered * ITEM_SIZE, ITEM_SIZE);
    }

    void storeHash(const UModelIndex & item, const UINT16 algorithm, const UINT32 offset,
                   const UINT8 form = StoredHashForms::Plain)
    {
        STORED_HASH_RECORD record = { };
        record.group = groups;
        record.offset = offset;
        record.algorithm = algorithm;
        record.form = form;
        REQUIRE(model.addRecord(item, record));
    }

    // A hash in an item over the whole of another one
    void addHash(const size_t holder, const size_t covered, const UINT8 result = IntegrityResults::Valid)
    {
        addCover(holder, covered, IntegrityMechanisms::Phoenix, result);
        storeHash(items[holder], TCG_HASH_ALGORITHM_ID_SHA256, HASH_PLACE);
    }

    // The numbers of the items whose hashes can be calculated anew, in their order
    std::string renewable() const
    {
        std::string numbers;
        const std::vector<RenewableHash> hashes = renewableHashes(&model);
        for (size_t i = 0; i < hashes.size(); i++) {
            CHECK(hashes[i].mechanism == IntegrityMechanisms::Phoenix);
            CHECK(hashes[i].algorithm == TCG_HASH_ALGORITHM_ID_SHA256);
            CHECK(hashes[i].offset == HASH_PLACE);
            numbers += (char)('0' + hashes[i].holder.row());
        }
        return numbers;
    }
};

TEST_CASE("A right hash that nothing covers can be calculated anew, a wrong one can't")
{
    HashTree tree;
    CHECK(tree.renewable().empty());
    tree.addHash(1, 5);
    tree.addHash(2, 6, IntegrityResults::Invalid);
    tree.addHash(3, 7, IntegrityResults::NotVerified);
    CHECK(tree.renewable() == "1");
}

TEST_CASE("A hash that a signature covers stays, unless the signature is wrong already")
{
    const struct {
        UINT8 result;
        std::string renewable;
    } cases[] = {
        { IntegrityResults::Valid, "" },
        { IntegrityResults::NotVerified, "" },
        { IntegrityResults::Invalid, "1" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        HashTree tree;
        tree.addHash(1, 5);
        tree.addCover(2, 1, IntegrityMechanisms::HpRanges, cases[i].result);
        CHECK(tree.renewable() == cases[i].renewable);
    }
}

TEST_CASE("Only a signature over a part of a flash descriptor keeps its hash")
{
    // The descriptor is the second item, and the signature has two ranges
    const struct {
        UINT32 first[2];
        UINT32 second[2];
        UINT8 form;
        size_t count;
    } cases[] = {
        { { 0, 8 * ITEM_SIZE }, { 0, 1 }, StoredHashForms::FlashDescriptor, 1 },
        { { ITEM_SIZE, 0x20 }, { ITEM_SIZE + 0x20, 0x20 }, StoredHashForms::FlashDescriptor, 1 },
        { { ITEM_SIZE + 0x20, 0x20 }, { ITEM_SIZE, 0x20 }, StoredHashForms::FlashDescriptor, 1 },
        { { ITEM_SIZE, 0x20 }, { ITEM_SIZE + 0x21, 0x1F }, StoredHashForms::FlashDescriptor, 0 },
        { { ITEM_SIZE, ITEM_SIZE - 1 }, { 0, 1 }, StoredHashForms::FlashDescriptor, 0 },
        { { 0, 1 }, { 2 * ITEM_SIZE, 1 }, StoredHashForms::FlashDescriptor, 1 }, // Not over the hash
        { { 0, 8 * ITEM_SIZE }, { 0, 1 }, StoredHashForms::Plain, 0 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        HashTree tree;
        tree.addCover(1, 1, IntegrityMechanisms::DescriptorHash, IntegrityResults::Valid);
        tree.storeHash(tree.items[1], TCG_HASH_ALGORITHM_ID_SHA256, HASH_PLACE, cases[i].form);
        tree.groups++;
        tree.addRange(tree.items[7], IntegrityMechanisms::AptioSignature, IntegrityResults::NotVerified,
                      cases[i].first[0], cases[i].first[1]);
        tree.addRange(tree.items[7], IntegrityMechanisms::AptioSignature, IntegrityResults::NotVerified,
                      cases[i].second[0], cases[i].second[1]);
        CHECK(renewableHashes(&tree.model).size() == cases[i].count);
    }
}

TEST_CASE("What covers a hash in a volume keeps the one in its copy too")
{
    const struct {
        size_t covered; // The first item is the volume with the hash, and its copy is the second one
        bool isCopy;
        std::string renewable;
    } cases[] = {
        { 1, true, "" },
        { 2, true, "" },
        { 2, false, "1" },
        { 3, true, "1" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        HashTree tree;
        tree.addHash(1, 5);
        tree.addCover(4, cases[i].covered, IntegrityMechanisms::HpRanges, IntegrityResults::Valid);
        VOLUME_COPY_RECORD copyRecord = { };
        copyRecord.base = 2 * ITEM_SIZE;
        if (cases[i].isCopy)
            REQUIRE(tree.model.addRecord(tree.items[1], copyRecord));
        CHECK(tree.renewable() == cases[i].renewable);
    }
}

TEST_CASE("What covers the place of a hash in the other copy of the boot block keeps it")
{
    // The boot blocks are items 4 and 5, and 6 and 7. The items in front belong to neither
    const std::vector<size_t> lastFiles = { 5, 7 };
    const struct {
        const char* name;
        size_t holder;
        size_t covered;
        std::string renewable;
    } cases[] = {
        { "a hash in the backup", 4, 6, "" },
        { "a hash in the main block", 6, 4, "" },
        { "what lies behind the place", 4, 7, "4" },
        { "a hash in front of the blocks", 3, 5, "3" },
        { "a hash in front, and the last file of the backup", 3, 6, "3" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(cases[i].name);
        HashTree tree(8, lastFiles);
        tree.addHash(cases[i].holder, 1);
        tree.addCover(0, cases[i].covered, IntegrityMechanisms::BootGuardIbb, IntegrityResults::Valid);
        CHECK(tree.renewable() == cases[i].renewable);
    }
    HashTree unsignedTree(8, lastFiles);
    unsignedTree.addHash(4, 1);
    unsignedTree.addHash(6, 1);
    CHECK(unsignedTree.renewable() == "46");

    // More copies than a real image has
    std::vector<size_t> many;
    for (size_t i = 0; i <= MAX_BIOS_COPIES; i++) {
        HashTree tree(MAX_BIOS_COPIES + 3, many);
        tree.addHash(1, 0);
        CHECK(tree.renewable() == "1");
        many.push_back(i + 2);
    }
    HashTree tree(MAX_BIOS_COPIES + 3, many);
    tree.addHash(1, 0);
    CHECK(tree.renewable().empty());
}

TEST_CASE("The hashes in a volume and in its copy are calculated anew when nothing covers them")
{
    HashTree tree;
    for (UINT32 item = 1; item < 3; item++) {
        tree.addHash(item, item + 4);
        VOLUME_COPY_RECORD copyRecord = { };
        copyRecord.base = (3 - item) * ITEM_SIZE;
        REQUIRE(tree.model.addRecord(tree.items[item], copyRecord));
    }
    CHECK(tree.renewable() == "12");
}

TEST_CASE("Only what covers bytes of the hash itself keeps it")
{
    const struct {
        UINT32 start;
        UINT32 size;
        std::string renewable;
    } cases[] = {
        { ITEM_SIZE, HASH_PLACE, "1" }, // Ends in front of the hash
        { ITEM_SIZE, HASH_PLACE + 1, "" },
        { ITEM_SIZE + HASH_PLACE + SHA256_HASH_SIZE - 1, 1, "" },
        { ITEM_SIZE + HASH_PLACE + SHA256_HASH_SIZE, 8, "1" }, // Begins behind it
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        HashTree tree;
        tree.addHash(1, 5);
        tree.groups++;
        tree.addRange(tree.items[2], IntegrityMechanisms::HpRanges, IntegrityResults::Valid, cases[i].start,
                      cases[i].size);
        CHECK(tree.renewable() == cases[i].renewable);
    }
}

TEST_CASE("The bytes of a signature keep a hash in them too")
{
    HashTree tree;
    tree.addHash(1, 5);
    tree.addCover(2, 6, IntegrityMechanisms::HpRanges, IntegrityResults::Valid);
    CHECK(tree.renewable() == "1");
    SIGNATURE_BLOCK_RECORD block = { };
    block.offset = ITEM_SIZE;
    block.size = ITEM_SIZE;
    block.group = tree.groups;
    REQUIRE(tree.model.addRecord(tree.items[1], block));
    CHECK(tree.renewable().empty());
}

TEST_CASE("A hash that covers itself doesn't keep itself")
{
    HashTree tree;
    tree.addHash(1, 1);
    CHECK(tree.renewable() == "1");
}

TEST_CASE("A hash over another one comes behind it, and both stay if a signature covers the outer one")
{
    HashTree tree;
    tree.addHash(1, 2);
    tree.addHash(2, 5);
    tree.addHash(3, 1);
    CHECK(tree.renewable() == "213");
    tree.addCover(4, 3, IntegrityMechanisms::HpRanges, IntegrityResults::NotVerified);
    CHECK(tree.renewable().empty());
}

TEST_CASE("Hashes that cover each other stay, and so does what they cover")
{
    HashTree tree;
    tree.addHash(1, 2);
    tree.addHash(2, 1);
    tree.addHash(3, 6);
    CHECK(tree.renewable() == "3");
    tree.addHash(2, 3); // For a second volume, with the other hash in it
    CHECK(tree.renewable().empty());
}

TEST_CASE("A hash without a known place keeps those it covers")
{
    HashTree tree;
    tree.addHash(1, 5);
    tree.addCover(2, 1, IntegrityMechanisms::ControllerHash, IntegrityResults::Valid);
    CHECK(tree.renewable().empty());
}

TEST_CASE("A hash in packed data stays")
{
    HashTree tree;
    const UModelIndex packed = tree.items[1];
    tree.model.setCompressed(packed, true);
    const UByteArray unpacked((int)ITEM_SIZE, 'u');
    tree.model.setUncompressedData(packed, unpacked);
    const UModelIndex inside =
        tree.model.addItem(0, Types::Section, 0, UString("inside"), UString(), UString(),
                           unpacked.left((int)HASH_PLACE), unpacked.mid((int)HASH_PLACE), UByteArray(), packed);
    tree.groups++;
    tree.addRange(inside, IntegrityMechanisms::Phoenix, IntegrityResults::Valid, 5 * ITEM_SIZE, ITEM_SIZE);
    tree.storeHash(inside, TCG_HASH_ALGORITHM_ID_SHA256, HASH_PLACE);
    CHECK(tree.renewable().empty());
}

TEST_CASE("No hash can be calculated anew when an item has more records than it can hold")
{
    HashTree tree;
    tree.addHash(1, 5);
    PIN_RECORD pin = { };
    pin.reason = PinReasons::NotUnderstood;
    pin.detail = NotUnderstoodCauses::RecordsDropped;
    REQUIRE(tree.model.addRecord(tree.items[6], pin));
    CHECK(tree.renewable().empty());
}

TEST_CASE("The hashes of a table entry can have their ranges on the table")
{
    HashTree tree;
    tree.groups++;
    const UModelIndex table = tree.model.index(0, 0);
    tree.addRange(table, IntegrityMechanisms::DellVolumeHash, IntegrityResults::Valid, 5 * ITEM_SIZE, ITEM_SIZE);
    tree.storeHash(tree.items[1], TCG_HASH_ALGORITHM_ID_SHA1, HASH_PLACE);
    tree.storeHash(tree.items[1], TCG_HASH_ALGORITHM_ID_SHA256, HASH_PLACE + SHA1_HASH_SIZE);
    const std::vector<RenewableHash> hashes = renewableHashes(&tree.model);
    REQUIRE(hashes.size() == 2);
    const UByteArray covered = tree.bytes.mid(5 * ITEM_SIZE, ITEM_SIZE);
    for (size_t i = 0; i < hashes.size(); i++) {
        CHECK((hashes[i].holder == tree.items[1]));
        REQUIRE(hashes[i].covered.size() == 1);
        CHECK(hashOver(hashes[i], tree.bytes) == hashOf(hashes[i].algorithm, covered));
    }
    CHECK(hashes[0].algorithm == TCG_HASH_ALGORITHM_ID_SHA1);
    CHECK(hashes[1].offset == HASH_PLACE + SHA1_HASH_SIZE);
}

TEST_CASE("An entry for several identical volumes has a hash as long as they are identical")
{
    HashTree tree;
    tree.addHash(1, 5);
    tree.addHash(1, 6);
    const std::vector<RenewableHash> hashes = renewableHashes(&tree.model);
    REQUIRE(hashes.size() == 1);
    REQUIRE(hashes[0].covered.size() == 2);
    CHECK(hashOver(hashes[0], tree.bytes).isEmpty());
    const UByteArray same = tree.bytes.left(5 * ITEM_SIZE) + UByteArray(2 * ITEM_SIZE, 's');
    CHECK(hashOver(hashes[0], same) == hashOf(TCG_HASH_ALGORITHM_ID_SHA256, UByteArray((int)ITEM_SIZE, 's')));
}

TEST_CASE("The hashes of an entry are made anew together or not at all")
{
    HashTree tree;
    tree.addHash(1, 5);
    tree.storeHash(tree.items[1], TCG_HASH_ALGORITHM_ID_SHA1, HASH_PLACE + SHA256_HASH_SIZE);
    CHECK(renewableHashes(&tree.model).size() == 2);
    tree.groups++;
    tree.addRange(tree.items[2], IntegrityMechanisms::HpRanges, IntegrityResults::Valid, ITEM_SIZE + HASH_PLACE,
                  1);
    CHECK(renewableHashes(&tree.model).empty());
}

TEST_CASE("Hashes over hashes over hashes are followed only so far")
{
    HashTree tree(9);
    for (size_t i = 1; i < 8; i++)
        tree.addHash(i, i + 1);
    CHECK(tree.renewable() == "4321");
}

TEST_CASE("An entry for several volumes stays if it is wrong for one of them")
{
    HashTree tree;
    tree.addHash(1, 5);
    tree.addHash(1, 6, IntegrityResults::Invalid);
    CHECK(tree.renewable().empty());
}

TEST_CASE("One hash can go over several ranges, in the order of their records")
{
    HashTree tree;
    tree.addHash(1, 6);
    tree.addRange(tree.items[1], IntegrityMechanisms::Phoenix, IntegrityResults::Valid, 5 * ITEM_SIZE, 1);
    tree.addRange(tree.items[1], IntegrityMechanisms::Phoenix, IntegrityResults::Valid, 7 * ITEM_SIZE, 2);
    const std::vector<RenewableHash> hashes = renewableHashes(&tree.model);
    REQUIRE(hashes.size() == 1);
    const UByteArray covered = UByteArray((int)ITEM_SIZE, 'g') + UByteArray("f") + UByteArray("hh");
    CHECK(hashOver(hashes[0], tree.bytes) == hashOf(TCG_HASH_ALGORITHM_ID_SHA256, covered));
}

TEST_CASE("There is no hash over bytes behind the image")
{
    HashTree tree;
    tree.addHash(1, 7);
    const std::vector<RenewableHash> hashes = renewableHashes(&tree.model);
    REQUIRE(hashes.size() == 1);
    CHECK_FALSE(hashOver(hashes[0], tree.bytes).isEmpty());
    CHECK(hashOver(hashes[0], tree.bytes.left(tree.bytes.size() - 1)).isEmpty());
}

TEST_SUITE_END();
}
