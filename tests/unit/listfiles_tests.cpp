/* listfiles_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of lists of changes together with the files they name
 */

#include <cstdlib>
#include <string>
#include <vector>
#if !defined(_WIN32)
#include <sys/stat.h>
#endif

#include "../../common/buildsession.h"
#include "../../common/files.h"
#include "../../common/formats/uefi/uefi_file.h"
#include "../../common/formats/uefi/uefi_section.h"
#include "../../common/listfiles.h"
#include "../../common/listresolver.h"
#include "../../common/utility.h"
#include "image_helpers.h"
#include "parsed_image.h"
#include "test_folder.h"
#include "unit_tests.h"

namespace {

TEST_SUITE_BEGIN("list files");

static const char FOLDER[] = "listfiles_tests";

static ImageChange changeOf(const UINT8 kind, const UModelIndex & index, const std::string & bytes = "",
                            const std::string & source = "")
{
    const ImageChange change = { kind, index, toBytes(bytes), uFromUtf8(source) };
    return change;
}

// The text of the list, which is the last of the files it is saved with
static std::string listText(const std::vector<NewFile> & files)
{
    REQUIRE_FALSE(files.empty());
    return textOf(files.back().bytes);
}

// The changes a saved list means, read back from its files
static std::vector<ImageChange> loaded(const Parsed & image, const std::string & listName)
{
    UByteArray text;
    REQUIRE(readFile(listName, text));
    ChangeList list;
    std::vector<ListRemark> problems;
    std::vector<ListRemark> notes;
    REQUIRE(readChangeList(text, list, problems, notes));
    const ListFiles files = readListFiles(listName, list);
    REQUIRE(files.unreadable.empty());
    const ResolvedList resolved = resolveChangeList(image.image(), list, files.bytes);
    CHECK(resolved.problems.empty());
    return resolved.changes;
}

// Whether changes do the same, wherever their data comes from
static bool areSame(const std::vector<ImageChange> & first, const std::vector<ImageChange> & second)
{
    if (first.size() != second.size())
        return false;
    for (size_t i = 0; i < first.size(); i++) {
        if (first[i].kind != second[i].kind
            || first[i].index != second[i].index
            || first[i].bytes != second[i].bytes)
            return false;
    }
    return true;
}

TEST_CASE("A saved list gives the same changes, with names relative to its folder where that leads to the files")
{
    TestFolder folder(FOLDER);
    TestFolder other("listfiles_other");
    const Parsed image(volumeOf(fileWith('A', 0x20), fileWith('B', 0x20), padFile(0x200)));
    const std::string file = fileWith('C', 0x20);
    const std::string umlaut = "b\xC3\xA4r \xD0\x96.ffs";
    const std::string near = folder.file(umlaut, file);
    const std::string list = folder.file("changes.txt");
    std::vector<ImageChange> changes;
    changes.push_back(changeOf(ChangeKinds::InsertBehind, image.file('A'), file, near));
    changes.push_back(changeOf(ChangeKinds::Remove, image.file('B')));
    std::vector<NewFile> files = listToFiles(image.image(), changes, list);
    REQUIRE(files.size() == 1);
    CHECK(files[0].name == list);
    CHECK(listText(files)
          == "insert after " + guidOf('A') + " file \"" + umlaut + "\"\nremove " + guidOf('B') + " file\n");
    REQUIRE(writeFiles(files));
    CHECK(areSame(loaded(image, list), changes));

    // A name for the working directory would lead to another file from the folder of the list
    changes[0].source = uFromUtf8(other.file("c.ffs", file));
    files = listToFiles(image.image(), changes, list);
    REQUIRE(files.size() == 2);
    CHECK(files[0].name == folder.file("changes.txt.1.bin"));
    CHECK(textOf(files[0].bytes) == file);
    REQUIRE(writeFiles(files));
    CHECK(areSame(loaded(image, list), changes));
}

#if !defined(_WIN32)

TEST_CASE("A file in another folder keeps its full name")
{
    TestFolder folder(FOLDER);
    TestFolder other("listfiles_other");
    const Parsed image(volumeOf(fileWith('A', 0x20), fileWith('B', 0x20), padFile(0x200)));
    const std::string file = fileWith('C', 0x20);
    char* const working = realpath(other.path.c_str(), NULL);
    REQUIRE(working);
    const std::string full = std::string(working) + "/c.ffs";
    free(working);
    REQUIRE(isSameFile(full, other.file("c.ffs", file)));
    const std::string list = folder.file("changes.txt");
    const std::vector<ImageChange> changes(1, changeOf(ChangeKinds::InsertBehind, image.file('A'), file, full));
    const std::vector<NewFile> files = listToFiles(image.image(), changes, list);
    REQUIRE(files.size() == 1);
    CHECK(listText(files).find(full) != std::string::npos);
    REQUIRE(writeFiles(files));
    CHECK(areSame(loaded(image, list), changes));
}

#endif

TEST_CASE("Data that no file holds any more gets one beside the list")
{
    TestFolder folder(FOLDER);
    const Parsed image(volumeOf(fileWith('A', 0x20), fileWith('B', 0x20), padFile(0x200)));
    const std::string list = folder.file("changes.txt");
    const std::string changed = folder.file("changed.ffs", fileWith('C', 0x20));
    const std::string removed = folder.file("removed.ffs", fileWith('D', 0x20));
    std::vector<ImageChange> changes;
    changes.push_back(changeOf(ChangeKinds::InsertBehind, image.file('A'), fileWith('C', 0x20), changed));
    changes.push_back(changeOf(ChangeKinds::InsertBehind, image.file('A'), fileWith('D', 0x20), removed));
    changes.push_back(changeOf(ChangeKinds::ReplaceBody, image.raw('A'), "patched"));
    changes.push_back(changeOf(ChangeKinds::ReplaceBody, image.raw('B'), "patched"));
    REQUIRE(folder.file("changed.ffs", fileWith('E', 0x20)) == changed);
    REQUIRE(removeFile(removed));
    REQUIRE(folder.file("changes.txt.2.bin", "of somebody else") != "");

    const std::vector<NewFile> files = listToFiles(image.image(), changes, list);
    REQUIRE(files.size() == 4);
    CHECK(files[0].name == folder.file("changes.txt.1.bin"));
    CHECK(files[1].name == folder.file("changes.txt.3.bin"));
    CHECK(files[2].name == folder.file("changes.txt.4.bin")); // For both patched sections
    CHECK(files[3].name == list);
    REQUIRE(writeFiles(files));
    CHECK(contentOf(folder.file("changes.txt.2.bin")) == "of somebody else");
    CHECK(areSame(loaded(image, list), changes));

    // Saved once more, the files that are there already are the right ones
    CHECK(listToFiles(image.image(), changes, list).size() == 1);
}

TEST_CASE("A name that no line can hold isn't lost")
{
    TestFolder folder(FOLDER);
    const Parsed image(volumeOf(fileWith('A', 0x20), fileWith('B', 0x20), padFile(0x200)));
    const std::string list = folder.file("changes.txt");
    const std::string source = folder.path + "/two\nlines.ffs";
    const std::vector<ImageChange> changes(
        1, changeOf(ChangeKinds::InsertBehind, image.file('A'), fileWith('C', 0x20), source));
    const std::vector<NewFile> files = listToFiles(image.image(), changes, list);
    REQUIRE(files.size() == 2);
    CHECK(files[0].name == folder.file("changes.txt.1.bin"));
    REQUIRE(writeFiles(files));
    CHECK(areSame(loaded(image, list), changes));
}

TEST_CASE("A list whose name ends with .utef is one in the exchange format, and means the same")
{
    TestFolder folder(FOLDER);
    const Parsed image(volumeOf(fileWith('A', 0x20), fileWith('B', 0x20), padFile(0x200)));
    const std::string near = folder.file("c \xD0\x96.ffs", fileWith('C', 0x20));
    std::vector<ImageChange> changes;
    changes.push_back(changeOf(ChangeKinds::InsertBehind, image.file('A'), fileWith('C', 0x20), near));
    changes.push_back(changeOf(ChangeKinds::ReplaceBody, image.raw('B'), "patched"));
    for (const std::string & name : { std::string("changes.utef"), std::string("OTHER.UTEF") }) {
        CAPTURE(name);
        const std::string list = folder.file(name);
        const std::vector<NewFile> files = listToFiles(image.image(), changes, list, "0.42.0");
        REQUIRE(files.size() == 2);
        CHECK(files[0].name == list + ".1.bin");
        const std::string start = "{\"kind\":\"start\",\"format\":\"utef\",\"version\":1,\"content\":\"changes\","
                                  "\"program\":\"UEFITool\",\"program_version\":\"0.42.0\"";
        CHECK(listText(files).compare(0, start.size(), start) == 0);
        REQUIRE(writeFiles(files));
        folder.file(name + ".1.bin", "patched");
        CHECK(areSame(loaded(image, list), changes));
    }
    // The ending counts, and not a part of the name
    const std::vector<NewFile> files = listToFiles(image.image(), changes, folder.file("a.utef.txt"));
    CHECK(listText(files).compare(0, 6, "insert") == 0);
}

TEST_CASE("A list in the exchange format names only files that every reader finds")
{
    TestFolder folder(FOLDER);
    const Parsed image(volumeOf(fileWith('A', 0x20), fileWith('B', 0x20), padFile(0x200)));
    const std::string data = fileWith('C', 0x20);
    // A dot at the end is lost on Windows, and an accent behind its letter is another name there
    const std::string sources[] = { folder.file("dot.", data), folder.file("e\xCC\x81.ffs", data),
                                    std::string("./") + folder.file("c.ffs", data) };
    for (const std::string & source : sources) {
        CAPTURE(source);
        const std::vector<ImageChange> changes(1,
                                               changeOf(ChangeKinds::InsertBehind, image.file('A'), data, source));
        const std::vector<NewFile> files = listToFiles(image.image(), changes, folder.path + "/a.utef");
        REQUIRE(files.size() == 2);
        CHECK(files[0].name == folder.path + "/a.utef.1.bin");
        CHECK(files[0].replacesNone);
        CHECK_FALSE(files[1].replacesNone);
        CHECK(listText(files).find("\"file\":\"a.utef.1.bin\"") != std::string::npos);
    }
    // The name of the list isn't in it, but those of its files are
    const std::vector<ImageChange> changes(1, changeOf(ChangeKinds::InsertBehind, image.file('A'), data));
    const std::vector<NewFile> files = listToFiles(image.image(), changes, folder.path + "/e\xCC\x81.utef");
    REQUIRE(files.size() == 2);
    CHECK(files[0].name == folder.path + "/changes.utef.1.bin");
    CHECK(files[1].name == folder.path + "/e\xCC\x81.utef");
}

TEST_CASE("The files of a list in the exchange format have to be what it says they are")
{
    TestFolder folder(FOLDER);
    folder.file("a.bin", "first");
    ChangeList list;
    list.isUtef = true;
    ChangeLine line;
    line.line = 2;
    line.kind = ChangeKinds::Replace;
    line.file = UString("a.bin");
    line.fileHash = hashOf(TCG_HASH_ALGORITHM_ID_SHA256, toBytes("first"));
    line.hasFileSize = true;
    line.fileSize = 5;
    list.lines.push_back(line);
    CHECK(readListFiles(folder.path + "/a.utef", list).unreadable.empty());
    line.line = 3;
    line.fileSize = 6;
    list.lines.push_back(line);
    line.line = 4;
    line.hasFileSize = false;
    line.fileHash = hashOf(TCG_HASH_ALGORITHM_ID_SHA256, toBytes("other"));
    list.lines.push_back(line);
    const ListFiles files = readListFiles(folder.path + "/a.utef", list);
    REQUIRE(files.unreadable.size() == 2);
    CHECK(files.unreadable[0].line == 3);
    CHECK(str(files.unreadable[0].text) == "a.bin has another size than the list says");
    CHECK(files.unreadable[1].line == 4);
    CHECK(str(files.unreadable[1].text) == "a.bin has another SHA-256 than the list says");
}

// WebAssembly has no pipes
#if !defined(_WIN32) && !defined(__EMSCRIPTEN__)
TEST_CASE("A list in the exchange format that comes from a pipe can name no files, as it has no folder")
{
    TestFolder folder(FOLDER);
    folder.file("a.bin", "first");
    const std::string pipe = folder.path + "/pipe";
    REQUIRE(mkfifo(pipe.c_str(), S_IRUSR | S_IWUSR) == 0);
    ChangeList list;
    list.isUtef = true;
    ChangeLine line;
    line.line = 2;
    line.kind = ChangeKinds::Replace;
    line.bytes = toBytes("new");
    list.lines.push_back(line);
    line.line = 3;
    line.bytes.clear();
    line.file = UString("a.bin");
    list.lines.push_back(line);
    const ListFiles files = readListFiles(pipe, list);
    CHECK(removeFile(pipe));
    REQUIRE(files.unreadable.size() == 1);
    CHECK(files.unreadable[0].line == 3);
    CHECK(str(files.unreadable[0].text) == "a.bin can't be read, as the list comes from a pipe and has no folder");
    REQUIRE(files.bytes.size() == 2);
    CHECK(textOf(files.bytes[0]) == "new");
    CHECK(files.bytes[1].isEmpty());
}

TEST_CASE("A list can't name what is no file, as a pipe would keep the program waiting, but a single change can")
{
    TestFolder folder(FOLDER);
    ChangeList list;
    ChangeLine line;
    line.line = 1;
    line.kind = ChangeKinds::Replace;
    line.file = UString("/dev/null");
    list.lines.push_back(line);
    const ListFiles files = readListFiles(folder.path + "/changes.txt", list);
    REQUIRE(files.unreadable.size() == 1);
    CHECK(str(files.unreadable[0].text) == "/dev/null can't be read, as it is no file");
    CHECK(readListFiles(std::string(), list).unreadable.empty());
}
#endif

TEST_CASE("The lines of a list get the files they name, and those that can't be read are named")
{
    TestFolder folder(FOLDER);
    folder.file("a.bin", "first");
    ChangeList list;
    std::vector<ListRemark> problems;
    std::vector<ListRemark> notes;
    const std::string text =
        "replace " + guidOf('A') + " a.bin\nremove " + guidOf('B') + "\nreplace " + guidOf('C') + " missing.bin\n";
    REQUIRE(readChangeList(toBytes(text), list, problems, notes));
    const ListFiles files = readListFiles(folder.path + "/changes.txt", list);
    REQUIRE(files.names.size() == 3);
    REQUIRE(files.bytes.size() == 3);
    CHECK(files.names[0] == folder.path + "/a.bin");
    CHECK(textOf(files.bytes[0]) == "first");
    CHECK(files.names[1].empty());
    CHECK(files.bytes[1].isEmpty());
    REQUIRE(files.unreadable.size() == 1);
    CHECK(files.unreadable[0].line == 3);
    CHECK(str(files.unreadable[0].text) == "missing.bin can't be read");
}

TEST_CASE("A new file can't have the name of what the changes are for or come from, nor one that can't be written")
{
    TestFolder folder(FOLDER);
    const std::string image = folder.file("image.bin", "image");
    const std::string used = folder.file("c.ffs", "file");
    const std::vector<std::string> sources(1, used);
    const std::string again = std::string("./") + FOLDER;
    CHECK(outputProblem(folder.path + "/new.bin", image, sources).empty());
    CHECK(outputProblem(again + "/image.bin", image, sources).find("is the image") != std::string::npos);
    CHECK(outputProblem(again + "/c.ffs", image, sources).find("come from") != std::string::npos);
    CHECK(outputProblem(FOLDER, image, sources).find("isn't a file") != std::string::npos);
    CHECK(outputProblem(again + "/missing/new.bin", image, sources).find("isn't there") != std::string::npos);
    const std::string guarded = folder.file("guarded.bin", "x");
    setProtected(guarded, true);
    CHECK((isRoot() || outputProblem(guarded, image, sources).find("write-protected") != std::string::npos));
    setProtected(guarded, false);
}

TEST_SUITE_END();

}
