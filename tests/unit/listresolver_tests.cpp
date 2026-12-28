/* listresolver_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of finding the items that a list of changes means.
 */

#include <string>
#include <vector>

#include "../../common/crypto/sha2.h"
#include "../../common/formats/amd/amd_microcode.h"
#include "../../common/formats/intel/intel_microcode.h"
#include "../../common/formats/uefi/uefi_file.h"
#include "../../common/formats/uefi/uefi_section.h"
#include "../../common/listresolver.h"
#include "../../common/types.h"
#include "../../common/utility.h"
#include "image_helpers.h"
#include "parsed_image.h"
#include "unit_tests.h"

namespace {

TEST_SUITE_BEGIN("list resolver");

static std::string hashOf(const Parsed & image)
{
    UINT8 hash[SHA256_HASH_SIZE] = { };
    sha256(image.bytes.constData(), (unsigned long)image.bytes.size(), hash);
    return str(hexBytes(std::string(reinterpret_cast<const char*>(hash), sizeof(hash))));
}

static ItemSpec specOf(const std::string & text)
{
    ChangeList list;
    std::vector<ListRemark> problems;
    std::vector<ListRemark> notes;
    REQUIRE(readChangeList(toBytes("image " + std::string(64, '0') + "\nkeep " + text), list, problems, notes));
    return list.lines[0].item;
}

// What a list means in an image, with one file for all lines
static ResolvedList resolved(const Parsed & image, const std::string & text, const std::string & file = "")
{
    ChangeList list;
    std::vector<ListRemark> problems;
    std::vector<ListRemark> notes;
    REQUIRE(readChangeList(toBytes(text), list, problems, notes));
    std::vector<UByteArray> files(list.lines.size());
    for (size_t i = 0; i < files.size(); i++) {
        if (!list.lines[i].file.isEmpty())
            files[i] = toBytes(file);
    }
    const ResolvedList result = resolveChangeList(image.image(), list, files);
    if (!result.problems.empty())
        CHECK(result.changes.empty());
    return result;
}

// The lines of remarks and their texts
static std::string textsOf(const std::vector<ListRemark> & remarks)
{
    std::string text;
    for (size_t i = 0; i < remarks.size(); i++)
        text += std::to_string((unsigned)remarks[i].line) + " " + str(remarks[i].text) + "\n";
    return text;
}

static bool holds(const std::string & text, const std::string & part)
{
    return text.find(part) != std::string::npos;
}

static UModelIndex addPart(TreeModel & model, const UINT32 offset, const UINT8 type, const UINT8 subtype,
                           const std::string & header, const UModelIndex & parent)
{
    return model.addItem(offset, type, subtype, UString("part"), UString(), UString(), toBytes(header),
                         toBytes(std::string(0x10, '.')), UByteArray(), parent);
}

// A microcode update as the parsers add it: all of it is the body, and only AMD's tag in front of one is a header
static UModelIndex addUpdate(TreeModel & model, const UINT32 offset, const UINT8 type, const std::string & tag,
                             const std::string & update, const UModelIndex & parent)
{
    return model.addItem(offset, type, 0, UString("update"), UString(), UString(), toBytes(tag), toBytes(update),
                         UByteArray(), parent);
}

TEST_CASE("Volumes, regions, microcode updates and places are found by what a line says")
{
    TreeModel model;
    const UModelIndex root =
        model.addItem(0, Types::Image, Subtypes::UefiImage, UString("image"), UString(), UString(), UByteArray(),
                      toBytes(std::string(0x400, '.')), UByteArray());
    const UModelIndex region = addPart(model, 0, Types::Region, Subtypes::MeRegion, "", root);
    const UModelIndex volume = addPart(model, 0x40, Types::Volume, Subtypes::Ffs2Volume, "", root);
    const UModelIndex plain = addPart(model, 0x80, Types::Volume, Subtypes::Ffs2Volume, "", root);
    VOLUME_RECORD volumeRecord = { };
    REQUIRE(model.addRecord(plain, volumeRecord));
    volumeRecord.hasExtendedHeader = TRUE;
    REQUIRE(ustringToGuid(uFromUtf8(guidOf('V')), volumeRecord.extendedHeaderGuid));
    REQUIRE(model.addRecord(volume, volumeRecord));
    std::string update(sizeof(INTEL_MICROCODE_HEADER), '\0');
    put(update, offsetof(INTEL_MICROCODE_HEADER, ProcessorSignature), 0x906EA, 4);
    const UModelIndex intel = addUpdate(model, 0xC0, Types::IntelMicrocode, "", update, root);
    update.assign(sizeof(AMD_MICROCODE_HEADER), '\0');
    put(update, offsetof(AMD_MICROCODE_HEADER, ProcessorSignature), 0xA212, 2);
    const UModelIndex amd = addUpdate(model, 0x140, Types::AmdMicrocode, "$UCODEVS", update, root);
    const UModelIndex inVolume = addPart(model, 0, Types::Padding, 0, "", volume);
    const struct {
        std::string text;
        std::vector<UModelIndex> expected;
    } cases[] = {
        { "volume " + guidOf('V'), std::vector<UModelIndex>(1, volume) },
        { "volume " + guidOf('W'), std::vector<UModelIndex>() },
        { "volume 00000000-0000-0000-0000-000000000000", std::vector<UModelIndex>() },
        { "region ME", std::vector<UModelIndex>(1, region) },
        { "region me", std::vector<UModelIndex>(1, region) },
        { "region BIOS", std::vector<UModelIndex>() },
        { "microcode 906EA", std::vector<UModelIndex>(1, intel) },
        { "microcode A212", std::vector<UModelIndex>(1, amd) },
        { "microcode A20F12", std::vector<UModelIndex>(1, amd) },
        { "microcode 906EB", std::vector<UModelIndex>() },
        { "at C0", std::vector<UModelIndex>(1, intel) },
        { "at C1", std::vector<UModelIndex>() },
        { "item 0", std::vector<UModelIndex>(1, root) },
        { "item 0.1.0", std::vector<UModelIndex>(1, inVolume) },
        { "item 0.1.1", std::vector<UModelIndex>() },
        { "item 1", std::vector<UModelIndex>() },
        { "item 0.4294967295", std::vector<UModelIndex>() },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(cases[i].text);
        CHECK(matchesOf(model, specOf(cases[i].text)) == cases[i].expected);
    }
    ItemSpec tooLarge = specOf("microcode 906EA");
    tooLarge.number |= (UINT64)1 << 32; // No update has a CPU ID of more than 32 bits
    CHECK(matchesOf(model, tooLarge).empty());
    const std::vector<UModelIndex> nested = matchesOf(model, specOf("at 40"));
    REQUIRE(nested.size() == 2);
    CHECK(nested[0] == volume);
    CHECK(nested[1] == inVolume);
    model.setAction(volume, Actions::Remove);
    CHECK(matchesOf(model, specOf("at 40")).empty());
    CHECK(matchesOf(model, specOf("item 0.1.0")).empty());
}

TEST_CASE("A microcode update of a parsed image is found by its CPU ID, and named by it in a list")
{
    const std::string update = microcodeUpdate(0x3D0, 0x400);
    const std::string name = "microcode 906A3";
    const Parsed image(volumeOf(ffsFile('U', EFI_FV_FILETYPE_RAW, update), fileWith('A', 0x20)));
    const UModelIndex item = firstItem(image.model, Types::IntelMicrocode);
    REQUIRE(item.isValid());
    const ResolvedList list = resolved(image, "replace " + name + " new.pdb", update);
    CHECK(textsOf(list.problems) == "");
    REQUIRE(list.changes.size() == 1);
    CHECK(list.changes[0].index == item);
    CHECK(textOf(writeChangeList(changeListOf(image.image(), list.changes))) == "replace " + name + " new.pdb\n");
}

TEST_CASE("Files and sections are found in packed data too, and sections by a GUID of their own")
{
    const std::string raw = ffsSection(EFI_SECTION_RAW, std::string(0x10, 'r'));
    const std::string ui = ffsSection(EFI_SECTION_USER_INTERFACE, std::string("n\0\0\0", 4));
    const std::string freeform = ffsSection(EFI_SECTION_FREEFORM_SUBTYPE_GUID, std::string(16, 'G') + "data");
    const std::string inner =
        volumeOf(fileWith('A', 0x20), ffsFile('T', EFI_FV_FILETYPE_FREEFORM, raw + ui + raw));
    const Parsed image(volumeOf(ffsFile('F', EFI_FV_FILETYPE_FREEFORM, freeform), fileWith('A', 0x30),
                                ffsFile('P', EFI_FV_FILETYPE_FIRMWARE_VOLUME_IMAGE,
                                        ffsSection(EFI_SECTION_FIRMWARE_VOLUME_IMAGE, inner))));
    const std::vector<UModelIndex> files = matchesOf(image.model, specOf(guidOf('A')));
    REQUIRE(files.size() == 2);
    CHECK(files[0] == image.file('A'));
    CHECK(matchesOf(image.model, specOf(guidOf('T') + " 19")).size() == 2);
    CHECK(matchesOf(image.model, specOf(guidOf('T') + " 15")).size() == 1);
    CHECK(matchesOf(image.model, specOf(guidOf('T') + " 10")).empty());
    // A section belongs to the file right around it
    CHECK(matchesOf(image.model, specOf(guidOf('P') + " 19")).empty());
    CHECK(matchesOf(image.model, specOf(guidOf('F') + " 18")).size() == 1);
    CHECK(matchesOf(image.model, specOf(guidOf('G') + " 18")).size() == 1);
}

TEST_CASE("A line that several items fit has to say which one it means")
{
    const std::string a = fileWith('A', 0x20);
    const Parsed image(volumeOf(a, fileWith('B', 0x20), padFile(0x100)) + volumeOf(fileWith('A', 0x30), a));
    const std::vector<UModelIndex> files = matchesOf(image.model, specOf(guidOf('A')));
    REQUIRE(files.size() == 3);
    const std::string remove = "remove " + guidOf('A');
    const ResolvedList none = resolved(image, remove);
    REQUIRE(none.problems.size() == 1);
    CHECK(none.problems[0].line == 1);
    CHECK(none.problems[0].matches == files);
    CHECK(holds(textsOf(none.problems), "3 items fit"));
    CHECK(holds(textsOf(none.problems), "1/3 and 3/3 hold the same"));
    CHECK(resolved(image, remove + " all").changes.size() == 3);
    const ResolvedList second = resolved(image, remove + " 2/3");
    REQUIRE(second.changes.size() == 1);
    CHECK(second.changes[0].index == files[1]);
    CHECK(second.changes[0].kind == ChangeKinds::Remove);
    CHECK(resolved(image, remove + " 3/3").changes[0].index == files[2]);
    CHECK(holds(textsOf(resolved(image, remove + " 2/2").problems), "1 3 items fit"));
    const std::string other = "remove " + guidOf('B');
    CHECK(resolved(image, other).changes.size() == 1);
    CHECK(resolved(image, other + " 1/1").changes.size() == 1);
    CHECK(resolved(image, other + " all").changes.size() == 1);
    CHECK(holds(textsOf(resolved(image, other + " 1/2").problems), "Only one item fits"));
    CHECK(holds(textsOf(resolved(image, "remove " + guidOf('C')).problems), "isn't in the image"));
}

TEST_CASE("Changes get the bytes and the name of their file")
{
    const Parsed image(volumeOf(fileWith('A', 0x20), fileWith('B', 0x20)));
    const ResolvedList list =
        resolved(image, "replace " + guidOf('A') + " 19 body new.bin\nkeep " + guidOf('B'), "new data");
    REQUIRE(list.changes.size() == 2);
    CHECK(list.changes[0].kind == ChangeKinds::ReplaceBody);
    CHECK(list.changes[0].index == image.raw('A'));
    CHECK(textOf(list.changes[0].bytes) == "new data");
    CHECK(list.changes[0].source == UString("new.bin"));
    CHECK(list.changes[1].kind == ChangeKinds::Keep);
    CHECK(list.changes[1].bytes.isEmpty());
}

TEST_CASE("The patches of a section are one change, and those that find nothing are notes")
{
    const Parsed image(volumeOf(fileWith('A', 0x20), fileWith('B', 0x20), fileWith('A', 0x10)));
    const std::string a = guidOf('A') + " 19 ";
    const ResolvedList list = resolved(image,
                                       a
                                           + "O:0:5858 P:4142:41\n"
                                           + guidOf('C')
                                           + " 19 P:41:42\n"
                                           + guidOf('B')
                                           + " 19 P:99:42\n"
                                           + a
                                           + "P:585841:595A41");
    CHECK(list.problems.empty());
    REQUIRE(list.changes.size() == 2);
    CHECK(list.changes[0].kind == ChangeKinds::ReplaceBody);
    CHECK(list.changes[0].index == image.raw('A'));
    CHECK(textOf(list.changes[0].bytes) == "YZ" + std::string(0x1E, 'A'));
    CHECK(textOf(list.changes[1].bytes) == "YZ" + std::string(0xE, 'A'));
    REQUIRE(list.notes.size() == 4);
    CHECK(list.notes[0].line == 1);
    CHECK(holds(textsOf(list.notes), "P:4142:41"));
    CHECK(list.notes[2].line == 2);
    CHECK(list.notes[3].line == 3);

    // Patches that leave everything as it was
    CHECK(holds(textsOf(resolved(image, a + "P:99:98").problems), "0 The list changes nothing"));
    CHECK(holds(textsOf(resolved(image, a + "O:0:41").problems), "0 The list changes nothing"));
    CHECK(holds(textsOf(resolved(image, "# Nothing").problems), "0 The list changes nothing"));
    CHECK(resolved(image, a + "P:99:98").changesNothing);
    CHECK_FALSE(resolved(image, a + "P:99:98\nremove " + guidOf('X')).changesNothing);
    CHECK_FALSE(resolved(image, a + "O:0:42").changesNothing);
    const ResolvedList outside = resolved(image, guidOf('B') + " 19 O:20:00\n" + a + "O:0:00");
    REQUIRE(outside.problems.size() == 1);
    CHECK(outside.problems[0].line == 1);
}

TEST_CASE("A patch line changes all sections that fit, or those that it says")
{
    const std::string a = fileWith('A', 0x20);
    const Parsed image(volumeOf(a, fileWith('B', 0x20), padFile(0x100)) + volumeOf(a, padFile(0x100)));
    const std::string patch = " P:41:42";
    const std::string sections = guidOf('A') + " 19";
    CHECK(resolved(image, sections + patch).changes.size() == 2);
    CHECK(resolved(image, sections + " all" + patch).changes.size() == 2);
    const std::vector<UModelIndex> both = matchesOf(image.model, specOf(sections));
    REQUIRE(both.size() == 2);
    const ResolvedList second = resolved(image, sections + " 2/2" + patch);
    REQUIRE(second.changes.size() == 1);
    CHECK(second.changes[0].index == both[1]);
    // A line that says which one it means has to find it
    CHECK(holds(textsOf(resolved(image, sections + " 2/3" + patch).problems), "1 2 items fit"));
    CHECK(holds(textsOf(resolved(image, guidOf('C') + " 19 all" + patch).problems), "isn't in the image"));
    CHECK(resolved(image, guidOf('C') + " 19" + patch + "\nremove " + guidOf('B')).problems.empty());
}

TEST_CASE("A line names the raw file or section that holds an image as any other")
{
    const std::string pe = peWithSection();
    const Parsed image(volumeOf(ffsFile('A', EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, pe + "tail")),
                                ffsFile('B', EFI_FV_FILETYPE_RAW, pe)));
    REQUIRE(countItems(image.model, Types::ExecutableImage) == 2);
    const std::string file = "replace " + guidOf('B') + " body new.bin";
    const ResolvedList list = resolved(image, guidOf('A') + " 19 P:7461696C:7461696D\n" + file, "new data");
    CHECK(list.problems.empty());
    REQUIRE(list.changes.size() == 2);
    CHECK(list.changes[0].index == image.raw('A'));
    CHECK(textOf(list.changes[0].bytes) == pe + "taim");
    CHECK(list.changes[1].index == image.file('B'));
    CHECK(list.changes[1].kind == ChangeKinds::ReplaceBody);
}

TEST_CASE("Two lines that can't both be done are a problem that names them")
{
    const Parsed image(volumeOf(fileWith('A', 0x20), fileWith('B', 0x20)));
    const std::string a = guidOf('A');
    const struct {
        std::string text;
        const char* first; // The line behind the one of the problem
        UINT32 second;
    } cases[] = {
        { "keep " + guidOf('B') + "\n" + a + " 19 P:41:42\nreplace " + a + " 19 body a.bin", "line 2", 3 },
        { "replace " + a + " a.ffs\n" + a + " 19 P:41:42", "line 1", 2 },
        { "remove " + a + "\n\nreplace " + a + " 19 body a.bin", "line 1", 3 },
        { "replace " + a + " 19 body a.bin\nremove " + a, "line 1", 2 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const ResolvedList list = resolved(image, cases[i].text, fileWith('A', 0x20));
        REQUIRE(list.problems.size() == 1);
        CHECK(list.problems[0].line == cases[i].second);
        CHECK(holds(textsOf(list.problems), cases[i].first));
    }
    // What doesn't fit its item is a problem of its own line
    const ResolvedList odd = resolved(image, "keep " + a + "\nremove item 0\nimage " + hashOf(image));
    REQUIRE(odd.problems.size() == 1);
    CHECK(odd.problems[0].line == 2);
}

TEST_CASE("Every line that can't be done is a problem, until there are too many of them")
{
    const Parsed image(volumeOf(fileWith('A', 0x20), fileWith('B', 0x20)));
    const std::string removal = "remove " + guidOf('A') + "\n";
    const std::string insertion = "insert after " + guidOf('B') + " c.ffs\n";
    const std::string file = fileWith('C', 0x20);
    const ResolvedList some =
        resolved(image, insertion + removal + insertion + removal + insertion + removal, file);
    REQUIRE(some.problems.size() == 2);
    CHECK(some.problems[0].line == 4);
    CHECK(some.problems[1].line == 6);
    CHECK(holds(str(some.problems[1].text), "in line 2"));

    std::string text;
    for (size_t i = 0; i < 1000; i++)
        text += removal;
    const ResolvedList many = resolved(image, text);
    REQUIRE(many.problems.size() > 20);
    CHECK(many.problems.size() < 200);
    CHECK(many.problems.back().line == many.problems.size() + 1);
    CHECK(holds(str(many.problems.back().text), "too many mistakes"));
}

TEST_CASE("A list for another image changes nothing, whatever its lines name")
{
    const Parsed image(volumeOf(fileWith('A', 0x20), fileWith('B', 0x20)));
    const std::string other = "# A comment\nimage " + std::string(64, 'A') + "\n";
    const std::string lines[] = { "remove " + guidOf('A'), "remove item 0.0.0\nkeep at 48",
                                  "remove " + guidOf('X') };
    for (size_t i = 0; i < sizeof(lines) / sizeof(lines[0]); i++) {
        CAPTURE(i);
        const ResolvedList list = resolved(image, other + lines[i]);
        CHECK(list.changes.empty());
        CHECK_FALSE(list.changesNothing);
        REQUIRE(list.problems.size() == 1);
        CHECK(list.problems[0].line == 2);
        CHECK(holds(textsOf(list.problems), "another image"));
    }
    CHECK(resolved(image, "image " + hashOf(image) + "\nkeep at 48").changes.size() == 1);
}

TEST_CASE("Changes that do the same to every item of a name are one line")
{
    const std::string a = fileWith('A', 0x20);
    const Parsed image(volumeOf(a, a, fileWith('B', 0x20), a));
    const std::vector<UModelIndex> files = matchesOf(image.model, specOf(guidOf('A')));
    REQUIRE(files.size() == 3);
    const UByteArray bytes = toBytes(a);
    const UString source("a.ffs");
    const ImageChange replaced[] = {
        { ChangeKinds::Replace, files[1], bytes, source },
        { ChangeKinds::Replace, files[0], bytes, source },
        { ChangeKinds::Replace, files[2], bytes, source },
    };
    const ImageChange kept = { ChangeKinds::Keep, image.file('B'), UByteArray(), UString() };
    const std::string name = "replace " + guidOf('A') + " file ";
    const std::string keep = "keep " + guidOf('B') + " file\n";

    std::vector<ImageChange> changes(replaced, replaced + 3);
    changes.push_back(kept);
    CHECK(textOf(writeChangeList(changeListOf(image.image(), changes))) == name + "all a.ffs\n" + keep);

    // Not all of them
    changes.erase(changes.begin());
    CHECK(textOf(writeChangeList(changeListOf(image.image(), changes)))
          == name + "1/3 a.ffs\n" + name + "3/3 a.ffs\n" + keep);

    // Another change between them
    changes.push_back(replaced[0]);
    CHECK(textOf(writeChangeList(changeListOf(image.image(), changes)))
          == name + "1/3 a.ffs\n" + name + "3/3 a.ffs\n" + keep + name + "2/3 a.ffs\n");

    // Other bytes, though they came from a file of the same name
    changes.assign(replaced, replaced + 3);
    changes[2].bytes = toBytes(fileWith('A', 0x30));
    CHECK(textOf(writeChangeList(changeListOf(image.image(), changes))).find("all") == std::string::npos);

    // Each of them twice, as insertions can be
    const ImageChange inserted[] = {
        { ChangeKinds::InsertBefore, files[0], bytes, source },
        { ChangeKinds::InsertBefore, files[0], bytes, source },
        { ChangeKinds::InsertBefore, files[1], bytes, source },
        { ChangeKinds::InsertBefore, files[2], bytes, source },
    };
    changes.assign(inserted, inserted + 4);
    const std::string before = "insert before " + guidOf('A') + " file ";
    CHECK(textOf(writeChangeList(changeListOf(image.image(), changes)))
          == before + "1/3 a.ffs\n" + before + "all a.ffs\n");
}

TEST_CASE("The list made of changes leads back to them")
{
    const std::string a = fileWith('A', 0x20);
    const std::string twice =
        ffsSection(EFI_SECTION_RAW, "first") + std::string(3, '\0') + ffsSection(EFI_SECTION_RAW, "again");
    const Parsed image(volumeOf(a, fileWith('B', 0x20), ffsFile('T', EFI_FV_FILETYPE_FREEFORM, twice))
                       + volumeOf(a, fileWith('C', 0x20)));
    const std::vector<UModelIndex> files = matchesOf(image.model, specOf(guidOf('A')));
    const std::vector<UModelIndex> sections = matchesOf(image.model, specOf(guidOf('T') + " 19"));
    REQUIRE(files.size() == 2);
    REQUIRE(sections.size() == 2);
    const UByteArray bytes = toBytes(a);
    const UString source("dir/all of a.ffs");
    const ImageChange all[] = {
        { ChangeKinds::Replace, files[1], bytes, source },
        { ChangeKinds::ReplaceBody, sections[1], bytes, source },
        { ChangeKinds::InsertBefore, image.file('B'), bytes, source },
        { ChangeKinds::InsertBehind, image.file('T'), bytes, source },
        { ChangeKinds::InsertInto, image.model.parent(files[0]), bytes, source },
        { ChangeKinds::Remove, files[0], UByteArray(), UString() },
        { ChangeKinds::Keep, image.file('C'), UByteArray(), UString() },
    };
    const size_t count = sizeof(all) / sizeof(all[0]);
    for (size_t length = 1; length <= count; length++) {
        CAPTURE(length);
        const std::vector<ImageChange> changes(all, all + length);
        const UByteArray written = writeChangeList(changeListOf(image.image(), changes));
        // Only the volume has nothing to go by but its place
        CHECK(holds(textOf(written), "image " + hashOf(image)) == (length > 4));
        const ResolvedList back = resolved(image, textOf(written), a);
        CHECK(textsOf(back.problems) == "");
        REQUIRE(back.changes.size() == length);
        for (size_t i = 0; i < length; i++) {
            CAPTURE(i);
            CHECK(back.changes[i].kind == changes[i].kind);
            CHECK(back.changes[i].index == changes[i].index);
            CHECK(back.changes[i].bytes == changes[i].bytes);
            CHECK(back.changes[i].source == changes[i].source);
        }
    }

    const Parsed flash(intelImage(false));
    const UModelIndex region = matchesOf(flash.model, specOf("region ME"))[0];
    const ImageChange change = { ChangeKinds::Replace, region, flash.model.body(region), UString("me.bin") };
    const ChangeList list = changeListOf(flash.image(), std::vector<ImageChange>(1, change));
    CHECK(textOf(writeChangeList(list)) == "replace region ME me.bin\n");
}

TEST_CASE("Which items hold the same is told only when a line fits few enough of them")
{
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        std::string volumes;
        for (size_t count = 0; count < 100 + i; count++)
            volumes += volumeOf(fileWith('A', 0x20), "");
        const Parsed image(volumes);
        const std::string text = textsOf(resolved(image, "remove " + guidOf('A')).problems);
        CHECK(holds(text, " items fit"));
        CHECK(holds(text, " hold the same") == (i == 0));
    }
}

TEST_SUITE_END();

}
