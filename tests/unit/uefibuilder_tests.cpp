/* uefibuilder_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of the console tool for changes, from its arguments to the files it leaves.
 */

#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#if !defined(_WIN32)
#include <sys/stat.h>
#endif

#include "../../common/files.h"
#include "../../UEFIBuilder/uefibuilder.h"
#include "../../common/buildsession.h"
#include "../../common/formats/uefi/uefi_file.h"
#include "../../common/formats/uefi/uefi_section.h"
#include "hashed_images.h"
#include "image_helpers.h"
#include "parsed_image.h"
#include "test_folder.h"
#include "unit_tests.h"

namespace {

TEST_SUITE_BEGIN("console tool");

static const char FOLDER[] = "uefibuilder_tests";

typedef std::vector<std::string> Words;

struct Run {
    UINT8 code;
    std::string out;
    std::string err;
};

static Run runWith(const Words & words)
{
    std::ostringstream out;
    std::ostringstream err;
    const UINT8 code = runBuilder(words, out, err);
    const Run run = { code, out.str(), err.str() };
    // Whoever finds no new image is told why
    CHECK((run.code == ExitCodes::Done) == run.err.empty());
    return run;
}

static bool holds(const std::string & text, const std::string & part)
{
    return text.find(part) != std::string::npos;
}

// A volume with a file, two with the same GUID, and free space
static std::string testImage()
{
    return volumeOf(fileWith('A', 0x20), fileWith('B', 0x20), fileWith('B', 0x30), padFile(0x200));
}

// A file whose section says that it is a PE32 image, which its data isn't
static std::string fileWithoutImage()
{
    return ffsFile('N', EFI_FV_FILETYPE_DRIVER, ffsSection(EFI_SECTION_PE32, std::string(0x40, 'N')));
}

// The image, and files that a list can use
struct BuilderFolder : TestFolder {
    std::string image;
    std::string output;

    BuilderFolder() : TestFolder(FOLDER)
    {
        image = file("image.bin", testImage());
        output = file("new.bin");
        file("new.bin.log");
        file("c.ffs", fileWith('C', 0x20));
        file("large.ffs", fileWith('C', 0x4000));
        file("strange.ffs", fileWithoutImage());
    }

    std::string list(const std::string & text) { return file("changes.txt", text); }
};

TEST_CASE("Each result has an exit code of its own, for a plan as well")
{
    BuilderFolder folder;
    const std::string a = guidOf('A');
    const std::string b = guidOf('B');
    const struct {
        std::string list;
        UINT8 code;
        const char* out;
        const char* err;
    } cases[] = {
        { "remove " + a, ExitCodes::Done, "Remove ", "" },
        { "replace " + a + " c.ffs", ExitCodes::Done, " with c.ffs (0.0.0 at 48h)", "" },
        { "delete " + a, ExitCodes::WrongList, "", "Line 1: delete is neither a change" },
        { "# Two\nremove " + b, ExitCodes::WrongList, "", "Line 2: 2 items fit " },
        { "remove " + guidOf('X'), ExitCodes::WrongList, "", " isn't in the image" },
        { "image " + std::string(64, '0') + "\nremove " + a, ExitCodes::WrongList, "",
          "Line 1: The list is for another image" },
        { "replace " + a + " large.ffs", ExitCodes::Refused, "Refused: ", "refused" },
        { "replace " + a + " strange.ffs", ExitCodes::OpenQuestions, "Question own-file: ", "--allow own-file" },
        { a + " 19 P:99:98", ExitCodes::NothingToChange, "Line 1: Nothing in ", "changes nothing" },
        { "keep " + a, ExitCodes::NothingToChange, "Keep ", "as it was" },
        { "replace " + a + " missing.ffs", ExitCodes::WrongFile, "", "Line 1: missing.ffs can't be read" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(cases[i].list);
        const std::string list = folder.list(cases[i].list);
        const Words plan = { folder.image, list, "--plan" };
        const Run planned = runWith(plan);
        CHECK(planned.code == cases[i].code);
        CHECK(holds(planned.out, cases[i].out));
        CHECK(holds(planned.err, cases[i].err));
        CHECK_FALSE(isThere(folder.output));
        CHECK_FALSE(isThere(folder.output + ".log"));

        const Words build = { folder.image, list, "-o", folder.output };
        const Run made = runWith(build);
        CHECK(made.code == cases[i].code);
        CHECK(holds(made.out, cases[i].out));
        CHECK(holds(made.err, cases[i].err));
        CHECK(isThere(folder.output) == (made.code == ExitCodes::Done));
        CHECK(isThere(folder.output + ".log") == (made.code == ExitCodes::Done));
        removeFile(folder.output);
        removeFile(folder.output + ".log");
    }
}

TEST_CASE("An open question is answered by its own name only, and one that isn't asked does no harm")
{
    BuilderFolder folder;
    const std::string list = folder.list("replace " + guidOf('A') + " strange.ffs");
    const Words wrong = { folder.image, list, "-o", folder.output, "--allow", "recovery" };
    CHECK(runWith(wrong).code == ExitCodes::OpenQuestions);
    CHECK_FALSE(isThere(folder.output));
    const Words right = { folder.image, list, "-o", folder.output, "--allow", "recovery", "--allow", "own-file" };
    const Run run = runWith(right);
    CHECK(run.code == ExitCodes::Done);
    CHECK(holds(run.out, "Allowed own-file: "));
    CHECK(isThere(folder.output));
}

TEST_CASE("Drivers get another order only with an answer, and a list of changes needs nothing new for it")
{
    BuilderFolder folder;
    const std::string image = folder.file("image.bin", volumeAround(packedVolume('P', pairedDrivers()), 0x200));
    folder.file("n.ffs", noisyDriver('N', noiseOf(0x1000, 'N')));
    const std::string list = folder.list("insert after " + guidOf('D') + " n.ffs");
    const Words asked = { image, list, "-o", folder.output };
    const Run open = runWith(asked);
    CHECK(open.code == ExitCodes::OpenQuestions);
    CHECK(holds(open.out, "Question start-order: "));
    CHECK_FALSE(isThere(folder.output));

    const Words answered = { image, list, "-o", folder.output, "--allow", "start-order" };
    REQUIRE(runWith(answered).code == ExitCodes::Done);
    const std::string first = contentOf(folder.output);
    CHECK(holds(contentOf(folder.output + ".log"), "Files in another order, by likeness"));
    removeFile(folder.output);
    REQUIRE(runWith(answered).code == ExitCodes::Done);
    CHECK(contentOf(folder.output) == first);
}

TEST_CASE("Packed data gets a larger window only with an answer, and the help names it")
{
    BuilderFolder folder;
    const std::string noise = noiseOf(0x10000, 1);
    const std::string twins = lzmaVolume({ noisyDriver('A', noise), noisyDriver('B', noise) }, 0x4000, 0x28000);
    const std::string image = folder.file("image.bin", volumeAround(twins, 0x200));
    folder.file("n.ffs", noisyDriver('N', noiseOf(0x1000, 'N')));
    const std::string list = folder.list("insert after " + guidOf('B') + " n.ffs");
    const Run open = runWith({ image, list, "-o", folder.output });
    CHECK(open.code == ExitCodes::OpenQuestions);
    CHECK(holds(open.out, "Question larger-window: "));
    CHECK(holds(open.out, "Packed with a window of 16 MB instead of 16 KB"));
    CHECK_FALSE(isThere(folder.output));

    CHECK(runWith({ image, list, "-o", folder.output, "--allow", "larger-window" }).code == ExitCodes::Done);
    CHECK(isThere(folder.output));
    CHECK(holds(runWith({ "--help" }).out, "larger-window"));
}

// The first bytes of the hash of a volume, as the log shows them
static std::string startOfHash(const std::string & volume)
{
    return str(UString(toBytes(sha2(volume, false).substr(0, 4)).toHex().constData())) + "...";
}

TEST_CASE("A file under a hash that nothing signs is removed without a question, and the log has both hashes")
{
    BuilderFolder folder;
    std::vector<std::string> files(1, fileWith('A', 0x100));
    files.push_back(fileWith('B', 0x100));
    const std::string image = imageHashedBy(HASHED_BY_INSYDE, files);
    const Words words = { folder.file("image.bin", image), "remove", guidOf('A'), "-o", folder.output };
    const Run run = runWith(words);
    CHECK(run.code == ExitCodes::Done);
    CHECK_FALSE(holds(run.out, "Question"));
    CHECK(holds(run.out, "Note: 1 hash calculated anew: Insyde flash map hash over 0h to 10000h"));
    const std::string changed = contentOf(folder.output);
    CHECK(changed.size() == image.size());
    const std::string text = "calculated anew, "
        + startOfHash(changed.substr(0, HASHED_VOLUME_SIZE))
        + ", was "
        + startOfHash(image.substr(0, HASHED_VOLUME_SIZE));
    CHECK(holds(contentOf(folder.output + ".log"), text));
}

TEST_CASE("A hash that has to stay is asked about, also when another one follows the same change")
{
    BuilderFolder folder;
    const std::string volume = ffsVolume({ fileWith('A', 0x100), fileWith('B', 0x100) }, HASHED_VOLUME_SIZE);
    const std::string image = folder.file("image.bin", imageHashedTwice(volume, volume));
    const std::string one = folder.list("remove " + guidOf('A') + " 1/2");
    const Words first = { image, one, "-o", folder.output, "--allow", "recovery" };
    const Run asked = runWith(first);
    CHECK(asked.code == ExitCodes::OpenQuestions);
    CHECK(holds(asked.out, "Question broken-hash: "));
    CHECK(holds(asked.out, "Lenovo OBB digest covers the change at 48h. It stands for the volume at 10000h too"));
    CHECK(holds(asked.out, "Note: 1 hash calculated anew: AMI v2 protected range hash over 0h to 10000h"));
    CHECK_FALSE(isThere(folder.output));

    // With the same change in both volumes, all hashes follow
    const Words both = { image,     folder.list("remove " + guidOf('A') + " all"), "-o", folder.output, "--allow",
                         "recovery" };
    const Run run = runWith(both);
    CHECK(run.code == ExitCodes::Done);
    CHECK_FALSE(holds(run.out, "broken-hash"));
    CHECK(holds(run.out, "Note: 3 hashes calculated anew, the first one: "));
}

TEST_CASE("A patch of a table corrects its checksum")
{
    BuilderFolder folder;
    const std::string revision("\x01\0\0\0", 4);
    const std::string table = acpiTable("SSDT", 0x40, 2, "OEMID TABLE_ID", revision, "INTL", revision);
    const std::string file = ffsFile('A', EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_RAW, table));
    const std::string image = folder.file("image.bin", ffsVolume({ file }));
    const Words words = { image, guidOf('A'), "19", "O:3F:01", "-o", folder.output };
    const Run run = runWith(words);
    CHECK(run.code == ExitCodes::Done);
    CHECK(holds(run.out, "Note: 1 checksum corrected: ACPI table SSDT TABLE_ID"));
    std::string changed = table;
    changed.back() = '\x01';
    putChecksum8(changed, 9);
    CHECK((contentOf(folder.output).find(changed) != std::string::npos));
}

TEST_CASE("The new image is what the engine makes, and its log says how")
{
    BuilderFolder folder;
    const std::string list =
        folder.list("replace " + guidOf('A') + " c.ffs\r\nremove " + guidOf('B') + " 1/2\r\n");
    const Words words = { folder.image, list, "-o", folder.output };
    const Run run = runWith(words);
    REQUIRE(run.code == ExitCodes::Done);
    CHECK(holds(run.out, "Saved as " + folder.output));
    CHECK_FALSE(holds(run.out, "What was done"));

    const Parsed before(testImage());
    std::vector<ImageChange> changes;
    const ImageChange replacement = { ChangeKinds::Replace, before.file('A'), toBytes(fileWith('C', 0x20)),
                                      UString() };
    const ImageChange removal = { ChangeKinds::Remove, before.file('B'), UByteArray(), UString() };
    changes.push_back(replacement);
    changes.push_back(removal);
    const BuildOutcome outcome = tryChanges(before.image(), changes);
    REQUIRE(outcome.canBeSaved());
    CHECK(contentOf(folder.output) == textOf(outcome.image));

    const std::string log = contentOf(folder.output + ".log");
    CAPTURE(log);
    CHECK(holds(log, "\nImage SHA-256: "));
    CHECK(holds(log, "\nNew image SHA-256: "));
    CHECK(holds(log, " with c.ffs"));
    CHECK(holds(log, "What was done\n  [0.0.0] "));
    CHECK_FALSE(holds(log, FOLDER));
}

TEST_CASE("A larger microcode update moves the others, and the log has the new addresses of the FIT")
{
    BuilderFolder folder;
    const std::string updates[] = { microcodeFor(0x906EA, 0x400), microcodeFor(0x906EB, 0x400) };
    const std::string image =
        folder.file("image.bin", microcodeImage({ updates[0], updates[1] }, 0x400, false, { 0, 0x400 }));
    const std::string larger = microcodeFor(0x906EA, 0x800);
    const std::string file = folder.file("larger.bin", larger);
    Words words = { image, "replace", "microcode", "906EA", file, "-o", folder.output };
    const Run asked = runWith(words);
    CHECK(asked.code == ExitCodes::OpenQuestions);
    CHECK(holds(asked.out, "Question recovery: "));
    CHECK(holds(asked.out, "Note: 1 microcode update moved from 418h to 818h"));
    CHECK_FALSE(isThere(folder.output));

    words.push_back("--allow");
    words.push_back("recovery");
    REQUIRE(runWith(words).code == ExitCodes::Done);
    CHECK(contentOf(folder.output).substr(MICROCODE_FILE_BODY, 0xC00) == larger + updates[1]);
    const std::string log = contentOf(folder.output + ".log");
    CAPTURE(log);
    CHECK(holds(log, " Moved from 418h to 818h"));
    CHECK(holds(log, " Address: 00000000FFFF1800h, was 00000000FFFF1400h"));
}

TEST_CASE("A microcode update that no place is left for is refused with the bytes it lacks")
{
    BuilderFolder folder;
    const std::string updates[] = { microcodeFor(0x906EA, 0x400), microcodeFor(0x906EB, 0x400) };
    const std::string image =
        folder.file("image.bin", microcodeImage({ updates[0], updates[1] }, 0x400, false, { 0, 0x400 }));
    const std::string file = folder.file("larger.bin", microcodeFor(0x906EA, 0x2000));
    const Words words = { image, "replace", "microcode", "906EA", file, "-o", folder.output };
    const Run run = runWith(words);
    CHECK(run.code == ExitCodes::Refused);
    CHECK(holds(run.out, " lacks 1000h bytes"));
    CHECK(holds(run.out, "Way out: Use a smaller update"));
    CHECK_FALSE(isThere(folder.output));
}

TEST_CASE("The log names the lines of a list that did nothing, in front of the changes")
{
    BuilderFolder folder;
    const std::string list = guidOf('A')
        + " 19 P:99:98\n"
        + guidOf('X')
        + " 19 P:00:01\n"
        + guidOf('A')
        + " 19 X:00:01\nremove "
        + guidOf('A');
    const Run run = runWith({ folder.image, folder.list(list), "-o", folder.output });
    REQUIRE(run.code == ExitCodes::Done);
    const std::string log = contentOf(folder.output + ".log");
    CAPTURE(log);
    CHECK(holds(log, "\n\nNot applied\n  Line 1: Nothing in "));
    CHECK(holds(log, "\n  Line 2: " + guidOf('X') + " 19 isn't in the image\n  Line 3: X:00:01 is skipped, "));
    CHECK(holds(log, "P: or O:\nChanges\n  Remove "));

    const Run other = runWith({ folder.image, "remove", guidOf('A'), "-o", folder.output });
    REQUIRE(other.code == ExitCodes::Done);
    CHECK_FALSE(holds(contentOf(folder.output + ".log"), "Not applied"));
}

TEST_CASE("The log is on the screen if it is asked for, also without an image")
{
    BuilderFolder folder;
    const std::string list = folder.list("remove " + guidOf('A'));
    const Words plan = { folder.image, list, "--plan", "--log" };
    CHECK(holds(runWith(plan).out, "What was done\n  [0.0.0] "));
    const Words refused = { folder.image, folder.list("replace " + guidOf('A') + " large.ffs"), "--plan",
                            "--log" };
    CHECK(holds(runWith(refused).out, "What was done\n  [0.0"));
}

TEST_CASE("Items that a line can mean are listed with the words that choose them")
{
    BuilderFolder folder;
    const Words words = { folder.image, folder.list("remove " + guidOf('B')), "--plan" };
    const std::string err = runWith(words).err;
    CHECK(holds(err, "\n  1/2  " + guidOf('B') + " (0.0.1 at "));
    CHECK(holds(err, "\n  2/2  " + guidOf('B') + " (0.0.2 at "));
}

TEST_CASE("A name from the image can't add lines of its own to what the tool says")
{
    BuilderFolder folder;
    std::string name("\n\0T\0h\0e\0 \0n\0e\0w\0\x1B\0[\0\0\0", 22);
    const std::string file = ffsFile('N', EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_USER_INTERFACE, name));
    const std::string image = folder.file("names.bin", volumeOf(file, file, fileWith('A', 0x20)));
    const Run single = runWith({ image, "remove", guidOf('N'), "1/2", "--plan", "--log" });
    CHECK(single.code == ExitCodes::Done);
    CHECK(holds(single.out, "Remove ?The new?[ ("));
    const Run several = runWith({ image, "remove", guidOf('N'), "--plan" });
    CHECK(several.code == ExitCodes::WrongList);
    CHECK(holds(several.err, "1/2  ?The new?[ ("));
    const std::string all = single.out + single.err + several.out + several.err;
    CHECK_FALSE(holds(all, "\nThe new?"));
    CHECK_FALSE(holds(all, "\x1B"));
}

TEST_CASE("A single change finds its file from the working directory, and needs no image named for a place")
{
    BuilderFolder folder;
    const Words replace = { folder.image, "replace", guidOf('A'), std::string(FOLDER) + "/c.ffs", "--plan" };
    CHECK(runWith(replace).code == ExitCodes::Done);
    const Words missing = { folder.image, "replace", guidOf('A'), "c.ffs", "--plan" };
    const Run run = runWith(missing);
    CHECK(run.code == ExitCodes::WrongFile);
    CHECK_FALSE(holds(run.err, "Line"));
    const Words place = { folder.image, "remove", "item", "0.0.0", "--plan" };
    CHECK(runWith(place).code == ExitCodes::Done);
    CHECK(runWith({ folder.image, folder.list("remove item 0.0.0"), "--plan" }).code == ExitCodes::WrongList);
}

TEST_CASE("Neither the image nor a file the changes use is written over")
{
    BuilderFolder folder;
    const std::string list = folder.list("replace " + guidOf('A') + " c.ffs");
    const std::string inFolder = std::string("./") + FOLDER + "/";
    const std::string logged = folder.file("image.bin.log", testImage());
    const struct {
        std::string image;
        std::string output;
    } cases[] = {
        { folder.image, folder.image },
        { folder.image, inFolder + "image.bin" },
        { folder.image, inFolder + "changes.txt" },
        { folder.image, inFolder + "c.ffs" },
        { logged, folder.image }, // Its log would have the name of the image that is read
        { folder.image, FOLDER },
        { folder.image, inFolder + "missing/new.bin" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(cases[i].output);
        const Words build = { cases[i].image, list, "-o", cases[i].output };
        CHECK(runWith(build).code == ExitCodes::WrongFile);
        const Words plan = { cases[i].image, list, "-o", cases[i].output, "--plan" };
        CHECK(runWith(plan).code == ExitCodes::WrongFile);
    }
    CHECK(contentOf(folder.image) == testImage());
    CHECK(contentOf(logged) == testImage());
    CHECK(contentOf(folder.path + "/c.ffs") == fileWith('C', 0x20));
}

TEST_CASE("An older image stays as it was until there is a new one")
{
    BuilderFolder folder;
    REQUIRE(writeFile(folder.output, toBytes("old")));
    const Words refused = { folder.image, folder.list("replace " + guidOf('A') + " large.ffs"), "-o",
                            folder.output };
    CHECK(runWith(refused).code == ExitCodes::Refused);
    CHECK(contentOf(folder.output) == "old");
    const Words done = { folder.image, folder.list("remove " + guidOf('A')), "-o", folder.output };
    CHECK(runWith(done).code == ExitCodes::Done);
    CHECK(contentOf(folder.output) != "old");
}

TEST_CASE("An older image or log that is protected is named before anything is built, for a plan as well")
{
    BuilderFolder folder;
    const std::string list = folder.list("remove " + guidOf('A'));
    const std::string log = folder.output + ".log";
    REQUIRE(writeFile(folder.output, toBytes("old")));
    REQUIRE(writeFile(log, toBytes("old log")));
    const std::string names[] = { folder.output, log };
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]) && !isRoot(); i++) {
        CAPTURE(names[i]);
        setProtected(names[i], true);
        const Run planned = runWith({ folder.image, list, "-o", folder.output, "--plan" });
        CHECK(planned.code == ExitCodes::WrongFile);
        CHECK(planned.out.empty());
        CHECK(holds(planned.err, ": " + names[i] + " is write-protected"));
        const Run made = runWith({ folder.image, list, "-o", folder.output });
        CHECK(made.code == ExitCodes::WrongFile);
        CHECK(made.err == planned.err);
        setProtected(names[i], false);
    }
    CHECK(contentOf(folder.output) == "old");
    CHECK(contentOf(log) == "old log");
}

#if !defined(_WIN32)
TEST_CASE("A folder that takes no new files is named before anything is built, for a plan as well")
{
    BuilderFolder folder;
    const std::string list = folder.list("remove " + guidOf('A'));
    REQUIRE(chmod(FOLDER, S_IRUSR | S_IXUSR) == 0);
    if (!isRoot()) {
        const Run planned = runWith({ folder.image, list, "-o", folder.output, "--plan" });
        CHECK(planned.code == ExitCodes::WrongFile);
        CHECK(planned.out.empty());
        CHECK(holds(planned.err, ": No new file can be made in the folder for " + folder.output));
        const Run made = runWith({ folder.image, list, "-o", folder.output });
        CHECK(made.code == ExitCodes::WrongFile);
        CHECK(made.err == planned.err);
    }
    REQUIRE(chmod(FOLDER, S_IRWXU) == 0);
    CHECK_FALSE(isThere(folder.output));
}
#endif

#if defined(_WIN32)
TEST_CASE("If another program has the older image or its log open, both stay as they were")
{
    BuilderFolder folder;
    const std::string log = folder.output + ".log";
    REQUIRE(writeFile(folder.output, toBytes("old")));
    REQUIRE(writeFile(log, toBytes("old log")));
    const Words words = { folder.image, folder.list("remove " + guidOf('A')), "-o", folder.output };
    const std::string names[] = { folder.output, log };
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        CAPTURE(names[i]);
        const std::ifstream isOpen(names[i].c_str(), std::ios::binary);
        REQUIRE(isOpen.good());
        const Run run = runWith(words);
        CHECK(run.code == ExitCodes::WrongFile);
        CHECK_FALSE(holds(run.out, "Saved"));
        CHECK(contentOf(folder.output) == "old");
        CHECK(contentOf(log) == "old log");
    }
    CHECK(runWith(words).code == ExitCodes::Done);
}
#endif

TEST_CASE("Files that can't be read, and what isn't an image, are named")
{
    BuilderFolder folder;
    const std::string list = folder.list("remove " + guidOf('A'));
    const std::string empty = folder.file("empty.bin", "");
    const std::string missing = folder.path + "/missing.bin";
    const Run noImage = runWith({ missing, list, "--plan" });
    CHECK(noImage.code == ExitCodes::WrongFile);
    CHECK(holds(noImage.err, missing + " can't be read"));
    CHECK(runWith({ folder.image, missing, "--plan" }).code == ExitCodes::WrongFile);
    const Run nothing = runWith({ empty, list, "--plan" });
    CHECK(nothing.code == ExitCodes::WrongFile);
    CHECK(holds(nothing.err, empty + " can't be read as an image"));
    const Run text = runWith({ folder.file("notes.txt", std::string(0x1000, 'n')), list, "--plan" });
    CHECK(text.code == ExitCodes::WrongFile);
    CHECK(holds(text.err, "/notes.txt isn't an image, or holds nothing that is known"));
}

TEST_CASE("Help and the version are no failure, and wrong words are one")
{
    const Run help = runWith({ "--help" });
    CHECK(help.code == ExitCodes::Done);
    CHECK(holds(help.out, "--allow"));
    const Run version = runWith({ "--version" });
    CHECK(version.code == ExitCodes::Done);
    CHECK(holds(version.out, "UEFIBuilder "));
    const Run none = runWith(Words());
    CHECK(none.code == ExitCodes::WrongArguments);
    CHECK(holds(none.err, "No image is named"));
    CHECK(holds(none.err, "--help"));
    CHECK(runWith({ "image.bin", "changes.txt" }).code == ExitCodes::WrongArguments);
}

TEST_SUITE_END();

}
