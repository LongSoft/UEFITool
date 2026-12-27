/* buildsession_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of the list of changes to an opened image and of trying it.
 */

#include <string>
#include <vector>

#include "../../common/buildsession.h"
#include "../../common/ffsbuilder.h"
#include "../../common/ffsparser.h"
#include "../../common/formats/uefi/uefi_capsule.h"
#include "../../common/formats/uefi/uefi_file.h"
#include "../../common/formats/uefi/uefi_section.h"
#include "../../common/types.h"
#include "../../common/utility.h"
#include "cbfs_images.h"
#include "image_helpers.h"
#include "parsed_image.h"
#include "unit_tests.h"

namespace {

TEST_SUITE_BEGIN("build session");

static ImageChange changeOf(const UINT8 kind, const UModelIndex & index, const std::string & bytes = "")
{
    const ImageChange change = { kind, index, toBytes(bytes), UString() };
    return change;
}

static bool holds(const std::string & text, const std::string & part)
{
    return text.find(part) != std::string::npos;
}

// What the session says against a change, empty if it takes it
static std::string problemOf(BuildSession & session, const ImageChange & change)
{
    const size_t count = session.list().size();
    UString problem;
    const UINT32 number = session.add(change, problem);
    CHECK((number == 0) == !problem.isEmpty());
    const size_t added = number == 0 ? 0 : 1;
    CHECK(session.list().size() == count + added);
    return str(problem);
}

TEST_CASE("Trying a replacement gives the image the builder makes of it")
{
    const Parsed before(volumeOf(fileWith('A', 0x20), fileWith('B', 0x20), padFile(0x400)));
    const UByteArray bytes = before.bytes;
    std::vector<ImageChange> changes;
    changes.push_back(changeOf(ChangeKinds::ReplaceBody, before.raw('A'), std::string(0x40, 'Z')));
    const BuildOutcome outcome = tryChanges(before.image(), changes);
    CHECK(outcome.canBeSaved());
    CHECK(outcome.questions.empty());
    std::string expected;
    REQUIRE(built(before, replacing(before.raw('A'), std::string(0x40, 'Z'), true), expected).error
            == ReplaceErrors::None);
    CHECK(textOf(outcome.image) == expected);
    CHECK(before.bytes == bytes);
}

TEST_CASE("Every kind of change reaches the builder")
{
    const Parsed before(volumeOf(fileWith('A', 0x20), fileWith('B', 0x20), padFile(0x800)));
    const UModelIndex volume = before.model.parent(before.file('A'));
    std::vector<ImageChange> changes;
    changes.push_back(changeOf(ChangeKinds::Replace, before.file('A'), fileWith('A', 0x40)));
    changes.push_back(changeOf(ChangeKinds::ReplaceBody, before.raw('B'), "BB"));
    changes.push_back(changeOf(ChangeKinds::InsertBefore, before.file('A'), fileWith('C', 0x20)));
    changes.push_back(changeOf(ChangeKinds::InsertBehind, before.file('A'), fileWith('D', 0x20)));
    changes.push_back(changeOf(ChangeKinds::InsertInto, volume, fileWith('E', 0x20)));
    changes.push_back(changeOf(ChangeKinds::Remove, before.file('B')));
    changes.push_back(changeOf(ChangeKinds::Keep, before.file('B')));
    changes.push_back(changeOf(0, before.file('B')));
    const ItemChanges sorted = itemChangesOf(changes);
    REQUIRE(sorted.replacements.size() == 2);
    CHECK_FALSE(sorted.replacements[0].isBody);
    CHECK(sorted.replacements[1].isBody);
    CHECK(textOf(sorted.replacements[1].bytes) == "BB");
    REQUIRE(sorted.insertions.size() == 3);
    CHECK(sorted.insertions[0].place == InsertPlaces::Before);
    CHECK(sorted.insertions[1].place == InsertPlaces::Behind);
    CHECK(sorted.insertions[2].place == InsertPlaces::Into);
    CHECK(sorted.insertions[2].index == volume);
    REQUIRE(sorted.removals.size() == 1);
    CHECK(sorted.removals[0] == before.file('B'));
    REQUIRE(sorted.kept.size() == 1);

    changes.resize(5);
    const BuildOutcome outcome = tryChanges(before.image(), changes);
    CHECK(outcome.canBeSaved());
    const Parsed after(textOf(outcome.image));
    CHECK(after.dataSize('B') == 2);
    CHECK(after.place('C') < after.place('A'));
    CHECK(after.place('A') < after.place('D'));
    CHECK(after.place('D') < after.place('B'));
    CHECK(after.place('B') < after.place('E'));
}

TEST_CASE("A file that is too large fits once another one is removed, in either order of the list")
{
    const Parsed before(volumeOf(fileWith('A', 0x20), fileWith('B', 0x800), fileWith('C', 0x20)));
    const ImageChange insertion = changeOf(ChangeKinds::InsertBehind, before.file('A'), fileWith('D', 0x700));
    const ImageChange removal = changeOf(ChangeKinds::Remove, before.file('B'));
    std::vector<ImageChange> changes(1, insertion);
    const BuildOutcome alone = tryChanges(before.image(), changes);
    CHECK_FALSE(alone.canBeSaved());
    CHECK(alone.image.isEmpty());
    REQUIRE(alone.refusals.size() == 1);
    CHECK(alone.refusals[0].kind == RefusalKinds::Build);
    CHECK(alone.refusals[0].error == ReplaceErrors::NoRoom);
    CHECK_FALSE(alone.log.empty());

    changes.push_back(removal);
    const BuildOutcome both = tryChanges(before.image(), changes);
    CHECK(both.canBeSaved());
    const std::vector<ImageChange> turned(changes.rbegin(), changes.rend());
    CHECK(tryChanges(before.image(), turned).image == both.image);
}

TEST_CASE("Changes that change nothing give the image as it was, with nothing refused or asked")
{
    const Parsed before(volumeOf(fileWith('A', 0x20), fileWith('B', 0x20)));
    std::vector<ImageChange> changes;
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        const BuildOutcome outcome = tryChanges(before.image(), changes);
        CHECK(outcome.image == before.bytes);
        CHECK_FALSE(outcome.isChanged);
        CHECK_FALSE(outcome.canBeSaved());
        CHECK(outcome.refusals.empty());
        CHECK(outcome.questions.empty());
        CHECK(outcome.notes.empty());
        changes.push_back(changeOf(ChangeKinds::Replace, before.file('A'), fileWith('A', 0x20)));
    }
}

TEST_CASE("A result that the parser can't read is refused with its reason")
{
    const Parsed before(volumeOf(fileWith('A', 0x20), fileWith('B', 0x20)));
    std::string capsule((size_t)before.bytes.size(), '\0');
    capsule.replace(0, sizeof(EFI_GUID), std::string(EFI_CAPSULE_GUID.constData(), sizeof(EFI_GUID)));
    std::vector<ImageChange> changes;
    changes.push_back(changeOf(ChangeKinds::Replace, before.model.index(0, 0), capsule));
    const BuildOutcome outcome = tryChanges(before.image(), changes);
    REQUIRE(outcome.refusals.size() == 1);
    CHECK(outcome.refusals[0].kind == RefusalKinds::NotParsed);
    TreeModel model;
    const USTATUS status = FfsParser(&model).parse(toBytes(capsule));
    REQUIRE(status != U_SUCCESS);
    CHECK(holds(str(outcome.refusals[0].tried.text), str(errorCodeToUString(status))));
    CHECK_FALSE(outcome.refusals[0].waysOut.isEmpty());
    CHECK_FALSE(outcome.canBeSaved());
}

TEST_CASE("What stands against changes before a build is refused without one")
{
    const std::string inner = topVolume(std::vector<std::string>(1, fileWith('A', 0x20)));
    const std::string file =
        ffsFile('F', EFI_FV_FILETYPE_FIRMWARE_VOLUME_IMAGE, ffsSection(EFI_SECTION_FIRMWARE_VOLUME_IMAGE, inner));
    const Parsed before(ffsVolume(std::vector<std::string>(1, file)));
    const std::vector<ImageChange> changes(1, changeOf(ChangeKinds::Remove, before.file('F')));
    const BuildOutcome outcome = tryChanges(before.image(), changes);
    REQUIRE(outcome.refusals.size() == 1);
    CHECK(outcome.refusals[0].kind == RefusalKinds::Container);
    CHECK(outcome.image.isEmpty());
    CHECK(outcome.log.empty());
}

TEST_CASE("The number of a change stays its own")
{
    const Parsed before(volumeOf(fileWith('A', 0x20), fileWith('B', 0x20), fileWith('C', 0x20)));
    BuildSession session(&before.model);
    CHECK_FALSE(session.takeBackLast());
    UString problem;
    CHECK(session.add(changeOf(ChangeKinds::Remove, before.file('A')), problem) == 1);
    CHECK(session.add(changeOf(ChangeKinds::Remove, before.file('B')), problem) == 2);
    CHECK(session.add(changeOf(ChangeKinds::Keep, before.file('C')), problem) == 3);
    CHECK(session.takeBack(2));
    CHECK_FALSE(session.takeBack(2));
    REQUIRE(session.list().size() == 2);
    CHECK(session.list()[0].number == 1);
    CHECK(session.list()[1].number == 3);
    CHECK(session.takeBackLast());
    CHECK(session.add(changeOf(ChangeKinds::Remove, before.file('B')), problem) == 4);
    REQUIRE(session.changes().size() == 2);
    CHECK(session.changes()[0].index == before.file('A'));
    CHECK(session.changes()[1].index == before.file('B'));
}

// The kinds of changes an item allows, as their numbers one behind the other
static std::string allowedKinds(const BuildSession & session, const UModelIndex & index)
{
    std::string kinds;
    for (UINT8 kind = 0; kind <= ChangeKinds::Keep + 1; kind++) {
        if (session.allows(index, kind))
            kinds += std::to_string(kind);
    }
    return kinds;
}

TEST_CASE("An item allows what the menu offers for it, whatever else is in the list")
{
    const std::string emptyFile = ffsFile('E', EFI_FV_FILETYPE_FREEFORM, "");
    Parsed before(volumeOf(fileWith('A', 0x20), padFile(0x400), emptyFile, fileWith('B', 0x20)));
    const UModelIndex volume = before.model.parent(before.file('A'));
    BuildSession session(&before.model);
    UString problem;
    REQUIRE(session.add(changeOf(ChangeKinds::Remove, before.file('A')), problem) != 0);
    CHECK(allowedKinds(session, before.file('A')) == "1234567");
    CHECK(allowedKinds(session, before.raw('A')) == "123467");
    CHECK(allowedKinds(session, volume) == "1257");
    CHECK(allowedKinds(session, before.model.index(1, 0, volume)) == "123467");
    CHECK(allowedKinds(session, before.model.index(2, 0, volume)) == "1234567");
    REQUIRE(before.model.type(before.model.index(4, 0, volume)) == Types::FreeSpace);
    CHECK(allowedKinds(session, before.model.index(4, 0, volume)) == "");
    CHECK(allowedKinds(session, UModelIndex()) == "");
    CHECK(session.list().size() == 1);

    before.model.setAction(before.file('B'), Actions::Remove);
    CHECK(allowedKinds(session, before.raw('B')) == "");
}

TEST_CASE("Items around volumes can only be replaced but for microcode, and those in packed data like all others")
{
    const std::string packed =
        ffsFile('P', EFI_FV_FILETYPE_FREEFORM, zlibSection(ffsSection(EFI_SECTION_RAW, "x")));
    const Parsed before(microcodeUpdate(0x7D0, 0x800) + std::string(0x800, 'p') + volumeOf(packed, padFile(0x20)));
    const BuildSession session(&before.model);
    const UModelIndex root = before.model.index(0, 0);
    REQUIRE(before.model.type(root) == Types::Image);
    CHECK(allowedKinds(session, root) == "");
    const UModelIndex microcode = firstItem(before.model, Types::IntelMicrocode);
    REQUIRE(microcode.isValid());
    CHECK(allowedKinds(session, microcode) == "1346");
    const UModelIndex padding = firstItem(before.model, Types::Padding);
    REQUIRE(padding.isValid());
    CHECK(allowedKinds(session, padding) == "1");
    const UModelIndex inside = firstOfSubtype(before.model, Types::Section, EFI_SECTION_RAW);
    REQUIRE(before.model.compressed(inside));
    CHECK(allowedKinds(session, inside) == "123467");
    CHECK(allowedKinds(session, before.model.parent(inside)) == "1234567");

    const Parsed intel(intelImage(false));
    const UModelIndex region = firstItem(intel.model, Types::Region);
    REQUIRE(region.isValid());
    CHECK(allowedKinds(BuildSession(&intel.model), region) == "1");
}

TEST_CASE("The modules of an ME code partition can't be changed, as something signed holds their hashes")
{
    TreeModel model;
    std::vector<std::string> messages;
    const UModelIndex partition = parseMeCodePartition(meCodePartition(false), model, messages);
    REQUIRE(partition.isValid());
    const BuildSession session(&model);
    std::vector<UModelIndex> modules = childrenOf(model, partition);
    const UModelIndex data = firstOfSubtype(model, Types::MeModule, Subtypes::HuffmanDataMeModule);
    REQUIRE(model.rowCount(data) == 2);
    modules.push_back(model.index(0, 0, data));
    modules.push_back(model.index(1, 0, data));
    for (size_t i = 0; i < modules.size(); i++) {
        CAPTURE(i);
        if (model.type(modules[i]) == Types::MeModule)
            CHECK(allowedKinds(session, modules[i]) == "");
    }
}

TEST_CASE("Only the body of an item that has a header can be replaced by itself")
{
    TreeModel model;
    const UModelIndex root = model.addItem(0, Types::Image, 0, UString("Image"), UString(), UString(),
                                           UByteArray(), toBytes("0123456789"), UByteArray(), UModelIndex());
    const UModelIndex bare = model.addItem(0, Types::Section, EFI_SECTION_RAW, UString("Bare"), UString(),
                                           UString(), UByteArray(), toBytes("01234"), UByteArray(), root);
    const UModelIndex whole = model.addItem(5, Types::Section, EFI_SECTION_RAW, UString("Whole"), UString(),
                                            UString(), toBytes("56"), toBytes("789"), UByteArray(), root);
    const BuildSession session(&model);
    CHECK(session.allows(bare, ChangeKinds::Replace));
    CHECK_FALSE(session.allows(bare, ChangeKinds::ReplaceBody));
    CHECK(session.allows(whole, ChangeKinds::ReplaceBody));
}

TEST_CASE("Changes that belong together come and go as one")
{
    const Parsed before(volumeOf(fileWith('A', 0x20), fileWith('B', 0x20), fileWith('C', 0x20)));
    BuildSession session(&before.model);
    UString problem;
    std::vector<ImageChange> changes;
    changes.push_back(changeOf(ChangeKinds::Remove, before.file('A')));
    changes.push_back(changeOf(ChangeKinds::Remove, before.model.parent(before.file('A'))));
    CHECK(session.addAll(changes, problem) == 0);
    CHECK(holds(str(problem), "can't be removed"));
    CHECK(session.list().empty());

    changes[1].index = before.file('B');
    changes.push_back(changeOf(ChangeKinds::Keep, before.file('C')));
    problem = UString();
    const UINT32 first = session.addAll(changes, problem);
    CHECK(problem.isEmpty());
    REQUIRE(session.list().size() == 3);
    CHECK(session.list()[0].number == first);
    CHECK(session.list()[2].number == first + 2);
    REQUIRE(session.add(changeOf(ChangeKinds::ReplaceBody, before.raw('C'), "x"), problem) != 0);
    CHECK(session.takeBackLast());
    CHECK(session.list().size() == 3);
    CHECK(session.takeBack(first + 1));
    CHECK(session.list().size() == 2);
    CHECK(session.takeBackLast());
    CHECK(session.list().empty());
    CHECK_FALSE(session.takeBackLast());
}

TEST_CASE("Nothing is added for no changes, nor when one of them loses another")
{
    const Parsed before(volumeOf(fileWith('A', 0x20), fileWith('B', 0x20)));
    BuildSession session(&before.model);
    UString problem;
    CHECK(session.addAll(std::vector<ImageChange>(), problem) == 0);
    CHECK_FALSE(problem.isEmpty());
    const std::vector<ImageChange> twice(2, changeOf(ChangeKinds::Remove, before.file('A')));
    CHECK(session.addAll(twice, problem) == 0);
    CHECK(holds(str(problem), "removed already"));
    CHECK(session.list().empty());
}

TEST_CASE("Changes are added up to the first one that can't be, with what it can't be together with")
{
    const Parsed before(volumeOf(fileWith('A', 0x20), fileWith('B', 0x20)));
    const ImageChange insertion = changeOf(ChangeKinds::InsertBehind, before.file('A'), fileWith('C', 0x20));
    const ImageChange removal = changeOf(ChangeKinds::Remove, before.file('B'));
    const std::string bad(0x30, 'x');
    // The place of the change that doesn't fit, among any number of others before and behind it
    for (size_t place = 0; place < 9; place++) {
        CAPTURE(place);
        std::vector<ImageChange> changes(9, insertion);
        changes[place].bytes = toBytes(bad);
        BuildSession session(&before.model);
        UString problem;
        UINT32 other = 0;
        const UINT32 first = session.add(removal, problem);
        CHECK(session.addFitting(changes, problem, other) == place);
        CHECK(session.list().size() == place + 1);
        CHECK(holds(str(problem), "isn't a whole file"));
        CHECK(other == 0);

        changes[place] = removal;
        CHECK(session.addFitting(changes, problem, other) == place);
        CHECK(session.list().size() == 2 * place + 1);
        CHECK(holds(str(problem), "is removed already"));
        CHECK(other == first);

        CHECK(session.addAll(changes, problem) == 0);
        CHECK(session.list().size() == 2 * place + 1);
        changes[place] = insertion;
        CHECK(session.addFitting(changes, problem, other) == changes.size());
        CHECK(problem.isEmpty());
        CHECK(session.list().size() == 2 * place + 1 + changes.size());
    }
}

TEST_CASE("An item that isn't built can't be changed")
{
    Parsed before(volumeOf(fileWith('A', 0x20), fileWith('B', 0x20)));
    BuildSession session(&before.model);
    CHECK(holds(problemOf(session, changeOf(ChangeKinds::Remove, UModelIndex())), "isn't in the image"));
    before.model.setAction(before.file('A'), Actions::Remove);
    CHECK(holds(problemOf(session, changeOf(ChangeKinds::Replace, before.raw('A'), "x")), "isn't in the image"));
    CHECK(problemOf(session, changeOf(ChangeKinds::Remove, before.file('B'))) == "");
}

TEST_CASE("Only files of volumes and sections can come and go, and only whole ones")
{
    const Parsed before(volumeOf(fileWith('A', 0x20), fileWith('B', 0x20)));
    const UModelIndex volume = before.model.parent(before.file('A'));
    const std::string file = fileWith('C', 0x20);
    BuildSession session(&before.model);
    CHECK(holds(problemOf(session, changeOf(ChangeKinds::Remove, volume)), "can't be removed"));
    CHECK(holds(problemOf(session, changeOf(ChangeKinds::InsertBefore, volume, file)), "Nothing can be inserted"));
    CHECK(holds(problemOf(session, changeOf(ChangeKinds::InsertInto, before.raw('A'), file)),
                "Nothing can be inserted"));
    CHECK(holds(problemOf(session, changeOf(ChangeKinds::InsertBefore, before.file('A'), "short")), "too small"));
    CHECK(holds(problemOf(session, changeOf(0, before.file('A'))), "kind"));
    CHECK(problemOf(session, changeOf(ChangeKinds::InsertBefore, before.file('A'), file)) == "");
    CHECK(problemOf(session, changeOf(ChangeKinds::InsertInto, before.file('A'), ffsSection(EFI_SECTION_RAW, "")))
          == "");
}

// An image in a raw file and one in a raw section, with data behind each, and a file behind the room for more
static std::string volumeWithImages(const std::string & inFile, const std::string & inSection, const size_t room)
{
    return volumeOf(ffsFile('A', EFI_FV_FILETYPE_RAW, inFile + "data"),
                    ffsFile('B', EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, inSection + "data")),
                    padFile(room), fileWith('C', 0x20));
}

TEST_CASE("The images in raw files and sections are built again with these, and change with their data")
{
    const std::string images[] = { peWithSection(), teWithSection() };
    for (int i = 0; i < 2; i++) {
        CAPTURE(i);
        const std::string & old = images[i];
        const std::string larger =
            i == 0 ? peWithSection(std::string(0x40, 'L')) : teWithSection(std::string(0x40, 'L'));
        REQUIRE(larger.size() == old.size() + 0x40);
        const Parsed before(volumeWithImages(old, old, 0x400));
        const std::string expected = volumeWithImages(larger, larger, 0x380);
        const UModelIndex holders[] = { before.file('A'), before.raw('B') };
        const UModelIndex children[] = { before.model.index(0, 0, holders[0]),
                                         before.model.index(0, 0, holders[1]) };
        std::string image;
        REQUIRE(built(before, ItemChanges(), image).error == ReplaceErrors::None);
        CHECK(image == textOf(before.bytes));

        // Either the image alone gets larger, with what is around it, or all that the file or section holds
        const ItemChanges inPlace =
            together(replacing(children[0], larger, false), replacing(children[1], larger, false));
        REQUIRE(built(before, inPlace, image).error == ReplaceErrors::None);
        CHECK(image == expected);
        std::vector<ImageChange> changes;
        for (int k = 0; k < 2; k++) {
            REQUIRE(before.model.type(children[k]) == Types::ExecutableImage);
            changes.push_back(changeOf(ChangeKinds::ReplaceBody, holders[k], larger + "data"));
        }
        const BuildOutcome outcome = tryChanges(before.image(), changes);
        CHECK(outcome.canBeSaved());
        CHECK(outcome.questions.empty());
        CHECK(textOf(outcome.image) == expected);
        const Parsed after(textOf(outcome.image));
        CHECK(countItems(after.model, Types::ExecutableImage) == 2);
        CHECK(after.messages == before.messages);

        // Other data needn't be an image
        changes[0].bytes = toBytes("other");
        changes[1].kind = ChangeKinds::Remove;
        changes[1].bytes = UByteArray();
        changes[1].index = before.file('B');
        const BuildOutcome others = tryChanges(before.image(), changes);
        CHECK(others.canBeSaved());
        const Parsed without(textOf(others.image));
        CHECK(countItems(without.model, Types::ExecutableImage) == 0);
        CHECK(textOf(without.model.body(without.file('A'))) == "other");
        CHECK(letters(without, without.model.parent(without.file('A'))).substr(0, 3) == "A_C");
    }
}

// The data of the file or section is replaced as a whole, so a window offers that, and nothing for the image
TEST_CASE("The image in a raw file or section takes no change of its own")
{
    const Parsed before(volumeWithImages(peWithSection(), peWithSection(), 0x400));
    BuildSession session(&before.model);
    const UModelIndex holders[] = { before.file('A'), before.raw('B') };
    for (int i = 0; i < 2; i++) {
        CAPTURE(i);
        const UModelIndex image = before.model.index(0, 0, holders[i]);
        REQUIRE(before.model.type(image) == Types::ExecutableImage);
        CHECK(session.allows(holders[i], ChangeKinds::ReplaceBody));
        for (UINT8 kind = ChangeKinds::Replace; kind <= ChangeKinds::Keep; kind++) {
            CAPTURE(kind);
            CHECK_FALSE(session.allows(image, kind));
        }
    }
}

TEST_CASE("Data that isn't a whole file or section can't take the place of one, nor come next to one")
{
    const Parsed before(volumeOf(fileWith('A', 0x20), fileWith('B', 0x20), padFile(0x400)));
    const UModelIndex volume = before.model.parent(before.file('A'));
    const UModelIndex file = before.file('A');
    const UModelIndex raw = before.raw('A');
    const std::string code = "MZ" + std::string(0x100, '\x90');
    const std::string whole = fileWith('C', 0x20);
    const std::string section = ffsSection(EFI_SECTION_RAW, "data");
    std::string wrongHeader = whole;
    wrongHeader[0] = (char)(wrongHeader[0] + 1);
    const struct {
        UINT8 kind;
        UModelIndex index;
        std::string bytes;
        const char* problem; // Empty if the change is taken
    } cases[] = {
        { ChangeKinds::Replace, file, code, "whole file" },
        { ChangeKinds::InsertBefore, file, code, "whole file" },
        { ChangeKinds::InsertBehind, file, code, "whole file" },
        { ChangeKinds::InsertInto, volume, code, "whole file" },
        { ChangeKinds::Replace, file, "MZ", "whole file" },
        { ChangeKinds::Replace, file, whole.substr(0, whole.size() - 1), "whole file" },
        { ChangeKinds::Replace, file, whole + "x", "whole file" },
        { ChangeKinds::Replace, file, wrongHeader, "whole file" },
        { ChangeKinds::Replace, file, section, "whole file" },
        { ChangeKinds::Replace, file, whole, "" },
        { ChangeKinds::InsertInto, volume, whole, "" },
        { ChangeKinds::Replace, raw, code, "whole section" },
        { ChangeKinds::InsertBehind, raw, code, "whole section" },
        { ChangeKinds::InsertInto, file, code, "whole section" },
        { ChangeKinds::Replace, raw, section.substr(0, section.size() - 1), "whole section" },
        { ChangeKinds::Replace, raw, section, "" },
        { ChangeKinds::InsertInto, file, section, "" },
        { ChangeKinds::ReplaceBody, file, code, "sections" },
        { ChangeKinds::ReplaceBody, file, "", "sections" },
        { ChangeKinds::ReplaceBody, file, section + code, "sections" },
        { ChangeKinds::ReplaceBody, file, section + section, "" },
        { ChangeKinds::ReplaceBody, raw, code, "" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        BuildSession session(&before.model);
        const std::string problem = problemOf(session, changeOf(cases[i].kind, cases[i].index, cases[i].bytes));
        CAPTURE(problem);
        CHECK(problem.empty() == (cases[i].problem[0] == '\0'));
        CHECK(holds(problem, cases[i].problem));
    }
}

TEST_CASE("Only a whole coreboot file can take the place of one")
{
    const std::string file = cbfsFile(CBFS_FILE_RAW, "changed", "data");
    const std::string empty = cbfsFile(CBFS_FILE_EMPTY, "", std::string(0x40, '\xFF'));
    std::string badName = file;
    badName[sizeof(CBFS_FILE_HEADER)] = '\x7F';
    const Parsed before(aligned(file) + aligned(empty));
    const UModelIndex index = firstItem(before.model, Types::CbfsFile);
    REQUIRE(str(before.model.text(index)) == "changed");
    const struct {
        UINT8 kind;
        std::string bytes;
        bool isTaken;
    } cases[] = {
        { ChangeKinds::Replace, "", false },
        { ChangeKinds::Replace, "hello", false },
        { ChangeKinds::Replace, "LARCHIVE" + std::string(12, '\0'), false },
        { ChangeKinds::Replace, file.substr(0, file.size() - 1), false },
        { ChangeKinds::Replace, badName, false },
        // The bytes up to the place for the next file can come with it, but no other file
        { ChangeKinds::Replace, aligned(file) + aligned(file), false },
        { ChangeKinds::Replace, file + std::string(CBFS_FILE_ALIGNMENT, '\xFF'), false },
        { ChangeKinds::Replace, file, true },
        { ChangeKinds::Replace, aligned(file), true },
        { ChangeKinds::Replace, aligned(file, 'x'), true },
        { ChangeKinds::Replace, empty, true },
        { ChangeKinds::ReplaceBody, "", true },
        { ChangeKinds::ReplaceBody, "hello", true },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        BuildSession session(&before.model);
        const std::string problem = problemOf(session, changeOf(cases[i].kind, index, cases[i].bytes));
        CAPTURE(problem);
        CHECK(problem.empty() == cases[i].isTaken);
        CHECK(holds(problem, "whole coreboot file") == !cases[i].isTaken);
    }
}

TEST_CASE("A file with a wrong header can be replaced by its own bytes")
{
    std::string wrong = fileWith('B', 0x20);
    wrong[16] = (char)(wrong[16] + 1);
    const Parsed before(volumeOf(fileWith('A', 0x20), wrong));
    BuildSession session(&before.model);
    CHECK(problemOf(session, changeOf(ChangeKinds::Replace, before.file('B'), wrong)) == "");
    CHECK(holds(problemOf(session, changeOf(ChangeKinds::Replace, before.file('A'), wrong)), "whole file"));
}

TEST_CASE("The free space of a volume is the builder's to arrange, and no file can lie behind it")
{
    const Parsed before(volumeOf(fileWith('A', 0x20), fileWith('B', 0x20)));
    const UModelIndex volume = before.model.parent(before.file('A'));
    const UModelIndex space = before.model.index(2, 0, volume);
    REQUIRE(before.model.type(space) == Types::FreeSpace);
    const std::string file = fileWith('C', 0x20);
    BuildSession session(&before.model);
    CHECK(holds(problemOf(session, changeOf(ChangeKinds::Replace, space, file)), "free space"));
    CHECK(holds(problemOf(session, changeOf(ChangeKinds::ReplaceBody, space, "x")), "free space"));
    CHECK(holds(problemOf(session, changeOf(ChangeKinds::Keep, space)), "free space"));
    CHECK(holds(problemOf(session, changeOf(ChangeKinds::InsertBehind, space, file)), "free space"));
    REQUIRE(problemOf(session, changeOf(ChangeKinds::InsertBefore, space, file)) == "");
    const BuildOutcome outcome = tryChanges(before.image(), session.changes());
    CHECK(outcome.canBeSaved());
    CHECK(Parsed(textOf(outcome.image)).dataSize('C') == 0x20);
}

TEST_CASE("An empty pad file can be replaced by a file, whatever size it has")
{
    const Parsed before(volumeOf(fileWith('A', 0x20), padFile(0x400), fileWith('B', 0x20)));
    const UModelIndex pad = before.model.index(1, 0, before.model.parent(before.file('A')));
    REQUIRE(before.model.subtype(pad) == EFI_FV_FILETYPE_PAD);
    const size_t sizes[] = { 0x20, 0x3FC, 0x500 };
    for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
        CAPTURE(i);
        std::vector<ImageChange> changes;
        changes.push_back(changeOf(ChangeKinds::Replace, pad, fileWith('C', sizes[i])));
        const BuildOutcome outcome = tryChanges(before.image(), changes);
        CHECK(outcome.isChanged);
        CHECK(outcome.canBeSaved());
        CHECK(Parsed(textOf(outcome.image)).dataSize('C') == sizes[i]);
    }
}

TEST_CASE("A change that another one would lose is turned down, and both items are named")
{
    const Parsed before(volumeOf(fileWith('A', 0x20), fileWith('B', 0x20)));
    const UModelIndex file = before.file('A');
    const UModelIndex raw = before.raw('A');
    const std::string fileName = str(before.model.name(file));
    const std::string rawName = str(before.model.name(raw));
    const std::string whole = fileWith('A', 0x40);
    const std::string section = ffsSection(EFI_SECTION_RAW, "data");
    const struct {
        ImageChange first;
        ImageChange second;
        const char* word; // On what happens to the first item, NULL if both changes can be
    } cases[] = {
        { changeOf(ChangeKinds::Replace, file, whole), changeOf(ChangeKinds::ReplaceBody, file, section),
          "replaced" },
        { changeOf(ChangeKinds::Replace, file, whole), changeOf(ChangeKinds::Remove, file), "replaced" },
        { changeOf(ChangeKinds::Remove, file), changeOf(ChangeKinds::Replace, file, whole), "removed" },
        { changeOf(ChangeKinds::Remove, file), changeOf(ChangeKinds::Remove, file), "removed" },
        { changeOf(ChangeKinds::Remove, file), changeOf(ChangeKinds::ReplaceBody, raw, "x"), "removed" },
        { changeOf(ChangeKinds::ReplaceBody, raw, "x"), changeOf(ChangeKinds::Remove, file), "replaced" },
        { changeOf(ChangeKinds::ReplaceBody, file, section), changeOf(ChangeKinds::InsertInto, file, section),
          "replaced" },
        { changeOf(ChangeKinds::Remove, file), changeOf(ChangeKinds::Keep, raw), "removed" },
        { changeOf(ChangeKinds::Keep, raw), changeOf(ChangeKinds::Remove, file), "kept" },
        { changeOf(ChangeKinds::InsertBefore, raw, section), changeOf(ChangeKinds::Remove, file), "inserted" },
        { changeOf(ChangeKinds::InsertBefore, file, whole), changeOf(ChangeKinds::InsertBefore, file, whole),
          NULL },
        { changeOf(ChangeKinds::InsertBefore, file, whole), changeOf(ChangeKinds::Remove, file), NULL },
        { changeOf(ChangeKinds::Replace, file, whole), changeOf(ChangeKinds::Keep, file), NULL },
        { changeOf(ChangeKinds::ReplaceBody, raw, "x"), changeOf(ChangeKinds::Remove, before.raw('B')), NULL },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        BuildSession session(&before.model);
        CHECK(problemOf(session, changeOf(ChangeKinds::Keep, before.file('B'))) == "");
        REQUIRE(problemOf(session, cases[i].first) == "");
        const std::string problem = problemOf(session, cases[i].second);
        CAPTURE(problem);
        if (!cases[i].word) {
            CHECK(problem == "");
            continue;
        }
        CHECK(holds(problem, cases[i].word));
        for (size_t k = 0; k < 2; k++) {
            const UModelIndex index = k == 0 ? cases[i].first.index : cases[i].second.index;
            const std::string name = index == file ? fileName : rawName;
            CHECK(holds(problem, name));
        }
    }
}

TEST_SUITE_END();

}
