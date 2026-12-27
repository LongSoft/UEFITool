/* parserinvariants_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Hand-built trees with one known defect each, so every rule is shown to fire on its own.
 */

#include <cstring>
#include <vector>

#include "unit_tests.h"
#include "../../common/parserinvariants.h"
#include "../../common/records.h"
#include "../../common/treemodel.h"
#include "../../common/types.h"

namespace {

static UByteArray image()
{
    UByteArray bytes;
    for (char c = 0; c < 16; c++)
        bytes += c;
    return bytes;
}

static UModelIndex add(TreeModel & model, UINT32 offset, const UByteArray & body, const UModelIndex & parent)
{
    const UINT8 type = parent.isValid() ? (UINT8)Types::Padding : (UINT8)Types::Image;
    return model.addItem(offset, type, 0, UString("item"), UString(), UString(), UByteArray(), body, UByteArray(),
                         parent);
}

// A pad file GUID record of a GUID of 16 copies of one byte
static UByteArray padRecord(const UINT8 guidByte)
{
    PAD_FILE_GUID_RECORD record;
    memset(&record.guid, guidByte, sizeof(record.guid));
    record.count = 1;
    return UByteArray(reinterpret_cast<const char*>(&record), (int)sizeof(record));
}

// The rules the model breaks over the test image
static std::vector<std::string> broken(TreeModel & model)
{
    std::vector<std::string> found;
    const std::vector<InvariantViolation> violations = ParserInvariants(&model).verify(image());
    for (size_t i = 0; i < violations.size(); i++)
        found.push_back(str(violations[i].rule));
    return found;
}

// A root over the whole image with two children, the second one at the given offset with the given body
static std::vector<std::string> rules(UINT32 rootOffset, const UByteArray & rootBody, UINT32 offset2,
                                      const UByteArray & body2)
{
    TreeModel model;
    const UModelIndex root = add(model, rootOffset, rootBody, UModelIndex());
    add(model, 0, image().left(8), root);
    add(model, offset2, body2, root);
    return broken(model);
}

static std::vector<std::string> only(const char* rule)
{
    return std::vector<std::string>(1, rule);
}

TEST_CASE("A tree whose children tile the image has no violations")
{
    CHECK(rules(0, image(), 8, image().mid(8)).empty());
}

TEST_CASE("Each defect is reported by its own rule")
{
    UByteArray other = image().mid(8);
    other[0] = 'X';
    CHECK(rules(0, image(), 10, image().mid(10)) == only("R2-gap"));
    CHECK(rules(0, image(), 6, image().mid(6)) == only("R2-overlap"));
    CHECK(rules(0, image(), 8, other) == only("R2-data"));
    CHECK(rules(0, image(), 8, image().mid(8) + ba("ab")) == only("R2-bounds"));
    CHECK(rules(4, image(), 8, image().mid(8)) == only("R1-offset"));

    UByteArray changed = image();
    changed[15] = 'X';
    const std::vector<std::string> found = rules(0, changed, 8, changed.mid(8));
    CHECK(found == only("R1-data"));
}

TEST_CASE("An item with two records of one item fact breaks R5")
{
    TreeModel model;
    const UModelIndex root = add(model, 0, image(), UModelIndex());
    const UModelIndex first = add(model, 0, image().left(8), root);
    const UModelIndex second = add(model, 8, image().mid(8), root);
    CHECK(model.addRecord(first, RecordKinds::Volume, ba("a")));
    CHECK(model.addRecord(first, RecordKinds::VolumeCut, ba("b")));
    // A volume keeps one record for each pad file GUID it holds
    CHECK(model.addRecord(first, RecordKinds::PadFileGuid, padRecord(0x11)));
    CHECK(model.addRecord(first, RecordKinds::PadFileGuid, padRecord(0x22)));
    CHECK(broken(model).empty());

    CHECK(model.addRecord(second, RecordKinds::Volume, ba("e")));
    CHECK(model.addRecord(second, RecordKinds::Volume, ba("f")));
    CHECK(broken(model) == only("R5-facts"));
}

TEST_CASE("A volume with two records of one pad file GUID breaks R5")
{
    TreeModel model;
    const UModelIndex root = add(model, 0, image(), UModelIndex());
    add(model, 0, image().left(8), root);
    const UModelIndex second = add(model, 8, image().mid(8), root);
    CHECK(model.addRecord(second, RecordKinds::PadFileGuid, padRecord(0x11)));
    CHECK(model.addRecord(second, RecordKinds::PadFileGuid, padRecord(0x11)));
    CHECK(broken(model) == only("R5-facts"));
}

TEST_CASE("Two copies of a volume at one place break R5, two at different places don't, and itself does")
{
    const struct {
        UINT32 bases[2];
        bool valid;
    } cases[] = { { { 0, 0x10 }, true }, { { 0x10, 0x10 }, false }, { { 0, 8 }, false } };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        TreeModel model;
        const UModelIndex root = add(model, 0, image(), UModelIndex());
        add(model, 0, image().left(8), root);
        const UModelIndex second = add(model, 8, image().mid(8), root);
        for (size_t c = 0; c < 2; c++) {
            VOLUME_COPY_RECORD copyRecord = { };
            copyRecord.base = cases[i].bases[c];
            copyRecord.relocated = (BOOLEAN)c;
            CHECK(model.addRecord(second, copyRecord));
        }
        CHECK(broken(model).empty() == cases[i].valid);
        if (!cases[i].valid)
            CHECK(broken(model) == only("R5-facts"));
    }
}

TEST_CASE("Two equal pins on an item break R5, two pins of different reasons don't")
{
    TreeModel model;
    const UModelIndex root = add(model, 0, image(), UModelIndex());
    add(model, 0, image().left(8), root);
    const UModelIndex second = add(model, 8, image().mid(8), root);
    PIN_RECORD pinRecord = { };
    pinRecord.reason = PinReasons::FfsFixedAttribute;
    CHECK(model.addRecord(second, pinRecord));
    pinRecord.reason = PinReasons::RomHole;
    CHECK(model.addRecord(second, pinRecord));
    CHECK(broken(model).empty());

    CHECK(model.addRecord(second, pinRecord));
    CHECK(broken(model) == only("R5-facts"));
}

TEST_CASE("Two equal recovery paths on an item break R5, two of different reasons don't")
{
    TreeModel model;
    const UModelIndex root = add(model, 0, image(), UModelIndex());
    add(model, 0, image().left(8), root);
    const UModelIndex second = add(model, 8, image().mid(8), root);
    RECOVERY_PATH_RECORD recoveryPathRecord = { };
    recoveryPathRecord.reason = RecoveryPathReasons::Fit;
    CHECK(model.addRecord(second, recoveryPathRecord));
    recoveryPathRecord.reason = RecoveryPathReasons::Acm;
    CHECK(model.addRecord(second, recoveryPathRecord));
    CHECK(broken(model).empty());

    CHECK(model.addRecord(second, recoveryPathRecord));
    CHECK(broken(model) == only("R5-facts"));
}

TEST_CASE("Unpacked data without a word on how they were packed break R3")
{
    TreeModel model;
    const UModelIndex root = add(model, 0, image(), UModelIndex());
    model.setCompressed(root, true);
    model.setUncompressedData(root, ba("abcd"));
    add(model, 0, ba("abcd"), root);
    CHECK(broken(model) == only("R3-packing"));
    model.setPacking(root, COMPRESSION_ALGORITHM_UNKNOWN);
    CHECK(broken(model).empty());
}

TEST_CASE("A pin on an item inside compressed data breaks R6")
{
    TreeModel model;
    const UModelIndex root = add(model, 0, image(), UModelIndex());
    const UModelIndex boundary = add(model, 0, image().left(8), root);
    add(model, 8, image().mid(8), root);
    model.setCompressed(boundary, true);
    model.setUncompressedData(boundary, ba("abcd"));
    model.setPacking(boundary, COMPRESSION_ALGORITHM_LZMA);
    const UModelIndex inside = add(model, 0, ba("abcd"), boundary);
    REQUIRE(model.compressed(inside));
    REQUIRE(broken(model).empty());

    // The item where compressed data begins is in the image, so it may carry a pin
    PIN_RECORD pinRecord = { };
    pinRecord.reason = PinReasons::RunsInPlace;
    CHECK(model.addRecord(boundary, pinRecord));
    CHECK(broken(model).empty());
    CHECK(model.addRecord(inside, pinRecord));
    CHECK(broken(model) == only("R6-pins"));
}

TEST_CASE("A pin in data the PSP decompresses doesn't break R6")
{
    TreeModel model;
    const UModelIndex root = add(model, 0, image(), UModelIndex());
    const UModelIndex boundary = add(model, 0, image().left(8), root);
    add(model, 8, image().mid(8), root);
    model.setCompressed(boundary, true);
    model.setUncompressedData(boundary, ba("abcd"));
    model.setPacking(boundary, COMPRESSION_ALGORITHM_LZMA);
    const UModelIndex inside = add(model, 0, ba("abcd"), boundary);
    PSP_DECOMPRESSION_RECORD pspRecord = { };
    pspRecord.destination = 0x9BFFFE0;
    REQUIRE(model.addRecord(boundary, pspRecord));

    PIN_RECORD pinRecord = { };
    pinRecord.reason = PinReasons::FfsFixedAttribute;
    CHECK(model.addRecord(inside, pinRecord));
    CHECK(broken(model).empty());
}

// The test image mapped to the 16 bytes below 4 GB: a root with two children of 8 bytes
static UModelIndex mappedImage(TreeModel & model)
{
    const UModelIndex root = add(model, 0, image(), UModelIndex());
    add(model, 0, image().left(8), root);
    add(model, 8, image().mid(8), root);
    ADDRESS_MAPPING_RECORD mappingRecord = { };
    mappingRecord.addressDiff = 0xFFFFFFF0;
    model.addRecord(root, mappingRecord);
    return root;
}

// A reference held in a field of 4 bytes
static REFERENCE_RECORD reference(const UINT32 field, const UINT64 value, const bool notFound)
{
    REFERENCE_RECORD referenceRecord = { };
    referenceRecord.value = value;
    referenceRecord.field = field;
    referenceRecord.width = 4;
    referenceRecord.encoding = ReferenceEncodings::PhysicalAddress;
    referenceRecord.notFound = notFound;
    return referenceRecord;
}

TEST_CASE("References in different fields of an item are fine, two in one field break R5")
{
    TreeModel model;
    const UModelIndex first = model.index(0, 0, mappedImage(model));
    CHECK(model.addRecord(first, reference(0, 0xFFFFFFF8, false)));
    CHECK(model.addRecord(first, reference(4, 0xFFFFFFFC, false)));
    CHECK(broken(model).empty());

    CHECK(model.addRecord(first, reference(4, 0xFFFFFFF8, false)));
    CHECK(broken(model) == only("R5-facts"));
}

TEST_CASE("A reference whose field runs past its item breaks R7")
{
    TreeModel model;
    const UModelIndex root = mappedImage(model);
    CHECK(model.addRecord(model.index(0, 0, root), reference(4, 0xFFFFFFF8, false)));
    CHECK(broken(model).empty());

    CHECK(model.addRecord(model.index(1, 0, root), reference(6, 0xFFFFFFF8, false)));
    CHECK(broken(model) == only("R7-references"));
}

TEST_CASE("A reference that resolves although marked not found breaks R7")
{
    TreeModel model;
    const UModelIndex first = model.index(0, 0, mappedImage(model));
    // An address below the mapped space leads nowhere, so marked not found, it is fine
    CHECK(model.addRecord(first, reference(0, 0x1000, true)));
    CHECK(broken(model).empty());

    CHECK(model.addRecord(first, reference(4, 0xFFFFFFF8, true)));
    CHECK(broken(model) == only("R7-references"));

    TreeModel unmarked;
    CHECK(unmarked.addRecord(unmarked.index(0, 0, mappedImage(unmarked)), reference(0, 0x1000, false)));
    CHECK(broken(unmarked) == only("R7-references"));
}

// A record of image bytes a hash covers
static INTEGRITY_RECORD integrity(const UINT8 mechanism, const UINT32 offset, const UINT32 size)
{
    INTEGRITY_RECORD integrityRecord = { };
    integrityRecord.offset = offset;
    integrityRecord.size = size;
    integrityRecord.group = 1;
    integrityRecord.algorithm = TCG_HASH_ALGORITHM_ID_SHA256;
    integrityRecord.mechanism = mechanism;
    integrityRecord.result = IntegrityResults::Valid;
    return integrityRecord;
}

TEST_CASE("Ranges of one mechanism on an item are fine, two integrity records alike break R5")
{
    TreeModel model;
    const UModelIndex first = model.index(0, 0, mappedImage(model));
    CHECK(model.addRecord(first, integrity(IntegrityMechanisms::AmiV3, 0, 4)));
    CHECK(model.addRecord(first, integrity(IntegrityMechanisms::AmiV3, 8, 4)));
    CHECK(broken(model).empty());

    CHECK(model.addRecord(first, integrity(IntegrityMechanisms::AmiV3, 8, 4)));
    CHECK(broken(model) == only("R5-facts"));
}

TEST_CASE("A signature block belongs to a signature of its item and lies in its bytes")
{
    const struct {
        UINT32 offset;
        UINT32 size;
        UINT32 group;
        std::string rule;
    } cases[] = {
        { 4, 4, 1, "" },
        { 4, 5, 1, "R8-integrity" },  // Past the end of the item
        { 16, 4, 1, "R8-integrity" }, // Behind it
        { 4, 0, 1, "R8-integrity" },
        { 4, 4, 2, "R8-integrity" }, // No signature has this number
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        TreeModel model;
        const UModelIndex first = model.index(0, 0, mappedImage(model));
        REQUIRE(model.fullSize(first) == 8);
        CHECK(model.addRecord(first, integrity(IntegrityMechanisms::AcmSignature, 0, 4)));
        SIGNATURE_BLOCK_RECORD blockRecord = { };
        blockRecord.offset = cases[i].offset;
        blockRecord.size = cases[i].size;
        blockRecord.group = cases[i].group;
        CHECK(model.addRecord(first, blockRecord));
        if (cases[i].rule.empty())
            CHECK(broken(model).empty());
        else
            CHECK(broken(model) == only(cases[i].rule.c_str()));
        // Two signatures of an item can leave out the same bytes, but each does so once
        if (i == 0) {
            CHECK(model.addRecord(first, blockRecord));
            CHECK(broken(model) == only("R5-facts"));
        }
    }

    // In front of the item
    TreeModel model;
    const UModelIndex second = model.index(1, 0, mappedImage(model));
    REQUIRE(model.base(second) == 8);
    CHECK(model.addRecord(second, integrity(IntegrityMechanisms::AcmSignature, 8, 4)));
    SIGNATURE_BLOCK_RECORD blockRecord = { };
    blockRecord.offset = 4;
    blockRecord.size = 4;
    blockRecord.group = 1;
    CHECK(model.addRecord(second, blockRecord));
    CHECK(broken(model) == only("R8-integrity"));
}

TEST_CASE("A stored hash lies in its item")
{
    const struct {
        UINT32 offset;
        std::string rule;
    } cases[] = {
        { 0x20, "" },
        { 0x21, "R8-integrity" },       // Its last byte lies behind the item
        { UINT32_MAX, "R8-integrity" }, // The end doesn't wrap around
        { 0, "" },                      // An entry of a table begins with it
    };
    const UByteArray bytes(0x40, 'h');
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        TreeModel model;
        const UModelIndex root = add(model, 0, bytes, UModelIndex());
        STORED_HASH_RECORD hashRecord = { };
        hashRecord.offset = cases[i].offset;
        hashRecord.algorithm = TCG_HASH_ALGORITHM_ID_SHA256;
        CHECK(model.addRecord(root, hashRecord));
        const std::vector<InvariantViolation> found = ParserInvariants(&model).verify(bytes);
        std::string rules;
        for (size_t k = 0; k < found.size(); k++)
            rules += str(found[k].rule);
        CHECK(rules == cases[i].rule);
    }
}

TEST_CASE("An integrity record past the image breaks R8")
{
    TreeModel model;
    const UModelIndex first = model.index(0, 0, mappedImage(model));
    CHECK(model.addRecord(first, integrity(IntegrityMechanisms::AmiV2, 8, 8)));
    CHECK(broken(model).empty());

    CHECK(model.addRecord(first, integrity(IntegrityMechanisms::AmiV2, 8, 9)));
    CHECK(broken(model) == only("R8-integrity"));
}

TEST_CASE("An item inside compressed data can have integrity records, as they cover bytes of the image")
{
    TreeModel model;
    const UModelIndex root = add(model, 0, image(), UModelIndex());
    const UModelIndex boundary = add(model, 0, image().left(8), root);
    add(model, 8, image().mid(8), root);
    model.setCompressed(boundary, true);
    model.setUncompressedData(boundary, ba("abcd"));
    model.setPacking(boundary, COMPRESSION_ALGORITHM_LZMA);
    const UModelIndex inside = add(model, 0, ba("abcd"), boundary);
    CHECK(model.addRecord(boundary, integrity(IntegrityMechanisms::Phoenix, 0, 16)));
    CHECK(broken(model).empty());

    CHECK(model.addRecord(inside, integrity(IntegrityMechanisms::Phoenix, 0, 16)));
    CHECK(broken(model).empty());

    CHECK(model.addRecord(inside, integrity(IntegrityMechanisms::Phoenix, 8, 9)));
    CHECK(broken(model) == only("R8-integrity"));
}

TEST_CASE("An integrity record of size 0 breaks R8 at another offset than 0, or if the hash is valid")
{
    TreeModel model;
    const UModelIndex root = mappedImage(model);
    INTEGRITY_RECORD unplaced = integrity(IntegrityMechanisms::AmiV2, 0, 0);
    unplaced.result = IntegrityResults::NotVerified;
    CHECK(model.addRecord(model.index(0, 0, root), unplaced));
    unplaced.result = IntegrityResults::Invalid;
    CHECK(model.addRecord(model.index(1, 0, root), unplaced));
    CHECK(broken(model).empty());

    CHECK(model.addRecord(model.index(1, 0, root), integrity(IntegrityMechanisms::AmiV2, 0, 0)));
    CHECK(broken(model) == only("R8-integrity"));

    TreeModel moved;
    unplaced.offset = 4;
    CHECK(moved.addRecord(moved.index(0, 0, mappedImage(moved)), unplaced));
    CHECK(broken(moved) == only("R8-integrity"));
}

}
