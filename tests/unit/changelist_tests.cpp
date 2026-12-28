/* changelist_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of reading, writing and resolving lists of changes.
 */

#include <string>
#include <vector>

#include "../../common/buildsession.h"
#include "../../common/changelist.h"
#include "../../common/utility.h"
#include "image_helpers.h"
#include "parsed_image.h"
#include "unit_tests.h"

namespace {

TEST_SUITE_BEGIN("change list");

static const std::string GUID_TEXT = "F7731B4C-58A2-4DF4-8980-5645D39ECE58";
static const std::string HASH_TEXT = "000102030405060708090A0B0C0D0E0F101112131415161718191A1B1C1D1E1F";

struct ReadList {
    ChangeList list;
    std::vector<ListRemark> problems;
    std::vector<ListRemark> notes;
    explicit ReadList(const std::string & text)
    {
        // On its own, as compilers can look at the problems first when both are in one line
        const bool isRead = readChangeList(toBytes(text), list, problems, notes);
        CHECK(isRead == problems.empty());
    }
    // The numbers of the lines with something wrong or skipped
    static std::string linesOf(const std::vector<ListRemark> & remarks)
    {
        std::string lines;
        for (size_t i = 0; i < remarks.size(); i++) {
            CHECK_FALSE(remarks[i].text.isEmpty());
            lines += std::to_string((unsigned)remarks[i].line) + " ";
        }
        return lines;
    }
};

// All fields of a list as text, but the numbers of its lines
static std::string described(const ChangeList & list)
{
    std::string text = str(hexBytes(textOf(list.imageHash))) + "\n";
    for (size_t i = 0; i < list.lines.size(); i++) {
        const ChangeLine & line = list.lines[i];
        const ItemSpec & item = line.item;
        text += str(usprintf("%u: %u %s %02X %s %" PRIX64, line.kind, item.kind,
                             str(guidToUString(item.guid, false)).c_str(), item.sectionType,
                             str(item.name).c_str(), item.number));
        for (size_t k = 0; k < item.rows.size(); k++)
            text += "." + std::to_string((unsigned)item.rows[k]);
        text += " " + std::to_string((int)item.isAll) + " " + std::to_string(item.which) + "/";
        text += std::to_string(item.count) + " [" + str(line.file) + "]";
        for (size_t k = 0; k < line.patches.size(); k++) {
            const BytePatch & patch = line.patches[k];
            text += str(usprintf(" %u:%llX:%s:%s", patch.isPattern, (unsigned long long)patch.offset,
                                 str(patch.find).c_str(), str(patch.replace).c_str()));
        }
        text += "\n";
    }
    return text;
}

static bool holds(const UString & text, const std::string & part)
{
    return str(text).find(part) != std::string::npos;
}

TEST_CASE("Every form of a line is read with all it says")
{
    const std::string file = "1 " + GUID_TEXT + " 00  0 0 0/0 ";
    const std::string none = " 00000000-0000-0000-0000-000000000000 00 ";
    const struct {
        std::string line;
        std::string expected;
    } cases[] = {
        { "replace " + GUID_TEXT + " a.ffs", "1: " + file + "[a.ffs]" },
        { "replace " + GUID_TEXT + " file a.ffs", "1: " + file + "[a.ffs]" },
        { "replace " + GUID_TEXT + " body a.bin", "2: " + file + "[a.bin]" },
        { "replace " + GUID_TEXT + " 10 body a.efi", "2: 2 " + GUID_TEXT + " 10  0 0 0/0 [a.efi]" },
        { "replace " + GUID_TEXT + " 1b 2/3 body a.bin", "2: 2 " + GUID_TEXT + " 1B  0 0 2/3 [a.bin]" },
        { "replace " + GUID_TEXT + " all a.ffs", "1: 1 " + GUID_TEXT + " 00  0 1 0/0 [a.ffs]" },
        { "replace volume " + GUID_TEXT + " fv.bin", "1: 3 " + GUID_TEXT + " 00  0 0 0/0 [fv.bin]" },
        { "replace region ME me.bin", "1: 4" + none + "ME 0 0 0/0 [me.bin]" },
        { "replace microcode 906EA all ucode.pdb", "1: 5" + none + " 906EA 1 0/0 [ucode.pdb]" },
        { "insert before " + GUID_TEXT + " a.ffs", "3: " + file + "[a.ffs]" },
        { "insert after " + GUID_TEXT + " a.ffs", "4: " + file + "[a.ffs]" },
        { "insert into volume " + GUID_TEXT + " 1/2 a.ffs", "5: 3 " + GUID_TEXT + " 00  0 0 1/2 [a.ffs]" },
        { "remove " + GUID_TEXT, "6: " + file + "[]" },
        { "remove " + GUID_TEXT + " file", "6: " + file + "[]" },
        { "remove " + GUID_TEXT + " 13 all", "6: 2 " + GUID_TEXT + " 13  0 1 0/0 []" },
        { "keep " + GUID_TEXT, "7: " + file + "[]" },
        { "keep at FF00h", "7: 6" + none + " FF00 0 0/0 []" },
        { "remove item 0.12.3", "6: 7" + none + " 0.0.12.3 0 0/0 []" },
        { GUID_TEXT + " 10 P:75.8:EB.8", "0: 2 " + GUID_TEXT + " 10  0 0 0/0 [] 1:0:75.8:EB.8" },
        { GUID_TEXT + " 10 O:1f:EB P:00:01", "0: 2 " + GUID_TEXT + " 10  0 0 0/0 [] 0:1F::EB 1:0:00:01" },
        { GUID_TEXT + " 10 2/3 P:75:EB", "0: 2 " + GUID_TEXT + " 10  0 0 2/3 [] 1:0:75:EB" },
        { GUID_TEXT + " 10 all P:75:EB", "0: 2 " + GUID_TEXT + " 10  0 1 0/0 [] 1:0:75:EB" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(cases[i].line);
        const ReadList read("image " + HASH_TEXT + "\n" + cases[i].line);
        CHECK(ReadList::linesOf(read.problems) == "");
        CHECK(ReadList::linesOf(read.notes) == "");
        CHECK(described(read.list) == HASH_TEXT + "\n" + cases[i].expected + "\n");
        REQUIRE(read.list.lines.size() == 1);
        CHECK(read.list.lines[0].line == 2);
        // What is written reads back as the same
        const ReadList again(textOf(writeChangeList(read.list)));
        CHECK(again.problems.empty());
        CHECK(described(again.list) == described(read.list));
    }
}

TEST_CASE("Comments and empty lines are skipped, and a sharp sign inside of a line is part of it")
{
    const ReadList read(
        "# replace\n\n  \t\n   # more\nremove " + GUID_TEXT + "\nreplace " + GUID_TEXT + " a #1.ffs\n");
    CHECK(read.problems.empty());
    CHECK(read.notes.empty());
    REQUIRE(read.list.lines.size() == 2);
    CHECK(read.list.lines[0].line == 5);
    CHECK(read.list.lines[1].line == 6);
    CHECK(read.list.lines[1].file == UString("a #1.ffs"));
    CHECK(ReadList("").list.lines.empty());
}

TEST_CASE("One list reads alike with the line ends, marks and spaces of any editor")
{
    const std::string plain =
        "remove " + GUID_TEXT + " 13\n" + GUID_TEXT + " 10 P:75:EB O:4:00\nreplace " + GUID_TEXT + " body b.bin\n";
    const ReadList read(plain);
    REQUIRE(read.problems.empty());
    const std::string expected = described(read.list);
    std::string windows;
    std::string tabs;
    std::string wide;
    for (size_t i = 0; i < plain.size(); i++) {
        const std::string letter(1, plain[i]);
        windows += plain[i] == '\n' ? " \r\n" : letter;
        tabs += plain[i] == ' ' ? "\t" : letter;
        wide += plain[i] == ' ' ? "  " : letter;
    }
    const std::string variants[] = { windows, "\xEF\xBB\xBF" + plain, tabs, wide,
                                     plain.substr(0, plain.size() - 1) };
    for (size_t i = 0; i < sizeof(variants) / sizeof(variants[0]); i++) {
        CAPTURE(i);
        const ReadList other(variants[i]);
        CHECK(other.problems.empty());
        CHECK(other.notes.empty());
        CHECK(described(other.list) == expected);
    }
}

TEST_CASE("What the old tool skipped in patches is skipped with a note")
{
    const ReadList read(GUID_TEXT
                        + " 10\n"
                        + GUID_TEXT
                        + " 10 P:75:EB X:1:2 O:4:00 // junk\n"
                        + GUID_TEXT
                        + "\n"
                        + GUID_TEXT
                        + " 10 1/2\n");
    CHECK(read.problems.empty());
    REQUIRE(ReadList::linesOf(read.notes) == "1 2 2 2 3 4 ");
    REQUIRE(read.list.lines.size() == 1);
    REQUIRE(read.list.lines[0].patches.size() == 2);
    CHECK(read.list.lines[0].patches[0].isPattern);
    CHECK(read.list.lines[0].patches[1].offset == 4);
    CHECK(holds(read.notes[1].text, "X:1:2"));
}

TEST_CASE("What doesn't fit is a problem of its line, and the others are still read")
{
    const std::string remove = "remove " + GUID_TEXT;
    const std::string faults[] = {
        "patch it", // No change begins like this
        "remov " + GUID_TEXT,
        "Remove " + GUID_TEXT,
        "remove",
        "remove F7731B4C-58A2-4DF4-8980", // No whole GUID
        "remove F7731B4C-58A2-4DF4-8980-5645D39ECE5X",
        remove + " 100",      // No type of a section
        remove + " 13 a.bin", // Something is left
        remove + " 0/2",
        remove + " 3/2",
        remove + " 1/",
        remove + " all 1/2",
        "replace " + GUID_TEXT, // No file
        "replace " + GUID_TEXT + " \"\"",
        "insert " + GUID_TEXT + " a.ffs", // No place
        "insert under " + GUID_TEXT + " a.ffs",
        "keep region",
        "keep microcode 906EG",
        "keep microcode 1906EA000", // More than 32 bits
        "keep at",
        "keep item 0..1",
        "keep item 0.1.",
        "keep item 0.A",
        "keep item 0.4294967296",
        "image " + HASH_TEXT, // Named already
        "image 0001",
        "image",
        GUID_TEXT + " 1G P:75:EB",
        GUID_TEXT + " 10 0/2 P:75:EB", // Nobody who wants one section gets all of them patched
        GUID_TEXT + " 10 3/2 P:75:EB",
        GUID_TEXT + " 10 1/ P:75:EB",
        GUID_TEXT + " 10 all 1/2 P:75:EB",
        GUID_TEXT + " 10 P:75:EB 1/2",
        GUID_TEXT + " 10 P:75:EB all",
        GUID_TEXT + " 10 P:7:E", // Odd digits
        GUID_TEXT + " 10 P:75:EBA",
        GUID_TEXT + " 10 P:7G:EB",
        GUID_TEXT + " 10 P::EB",
        GUID_TEXT + " 10 P:75:",
        GUID_TEXT + " 10 P:75",
        GUID_TEXT + " 10 P:75:EB:00",
        GUID_TEXT + " 10 O:XY:EB",
        GUID_TEXT + " 10 O::EB",
        GUID_TEXT + " 10 O:123456789:EB",
    };
    std::string text = "image " + HASH_TEXT + "\n";
    std::string lines;
    const size_t count = sizeof(faults) / sizeof(faults[0]);
    for (size_t i = 0; i < count; i++) {
        text += faults[i] + "\n";
        lines += std::to_string(i + 2) + " ";
        CAPTURE(faults[i]);
        CHECK(ReadList::linesOf(ReadList("image " + HASH_TEXT + "\n" + faults[i] + "\n" + remove).problems)
              == "2 ");
    }
    const ReadList read(text + remove);
    CHECK(ReadList::linesOf(read.problems) == lines);
    REQUIRE(read.list.lines.size() == 1);
    CHECK(read.list.lines[0].line == count + 2);
}

TEST_CASE("Places in an image need the image named, wherever in the list")
{
    CHECK(ReadList::linesOf(ReadList("remove at 1000\nremove " + GUID_TEXT + "\nkeep item 0.1").problems)
          == "1 3 ");
    CHECK(ReadList("remove at 1000\nimage " + HASH_TEXT).problems.empty());
}

TEST_CASE("The name of a file is the rest of the line")
{
    const std::string begin = "replace " + GUID_TEXT + " ";
    const struct {
        std::string rest;
        std::string file;
    } cases[] = {
        { "my new  driver.ffs \t ", "my new  driver.ffs" },
        { "C:\\new\\a.ffs", "C:\\new\\a.ffs" },
        { "10", "10" }, // A word is a type, a choice or \"body\" only if another one follows for the file
        { "1 of 2.ffs", "1 of 2.ffs" }, // Types have two digits
        { "all", "all" },
        { "body", "body" },
        { "body body", "body" },
        { "\"body of it.ffs\"", "body of it.ffs" },
        { "\" a \"", " a " },
        { "\"a\" b", "\"a\" b" },
        { "\xD0\x91\xD0\x98\xD0\x9E\xD0\xA1.bin", "\xD0\x91\xD0\x98\xD0\x9E\xD0\xA1.bin" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(cases[i].rest);
        const ReadList read(begin + cases[i].rest);
        REQUIRE(read.list.lines.size() == 1);
        CHECK(uToUtf8(read.list.lines[0].file) == cases[i].file);
    }
    // Names that look like something else survive being written
    const char* const names[] = { "10 x.ffs", "all of it.ffs", "1/2 x", "body x.ffs", "file x", " x",
                                  "x ",       "\"x\"",         "x y",   "all",        "\"",     "\xD0\x91" };
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        CAPTURE(names[i]);
        ReadList read(begin + "a.ffs");
        REQUIRE(read.list.lines.size() == 1);
        for (UINT8 kind = ChangeKinds::Replace; kind <= ChangeKinds::InsertInto; kind++) {
            read.list.lines[0].kind = kind;
            read.list.lines[0].file = uFromUtf8(names[i]);
            const ReadList again(textOf(writeChangeList(read.list)));
            CHECK(described(again.list) == described(read.list));
        }
    }
}

TEST_CASE("A file name that no line can hold is a problem when the list is read, and never another change")
{
    const std::string rests[] = { " a.ffs", " 19 body a.ffs", " body a.ffs", " 1/2 a.ffs", " all a.ffs" };
    const char* const names[] = { "", "a\nremove 00000000-0000-0000-0000-000000000000", "a\rb", "a\x01" };
    for (size_t i = 0; i < sizeof(rests) / sizeof(rests[0]); i++) {
        for (size_t k = 0; k < sizeof(names) / sizeof(names[0]); k++) {
            CAPTURE(i);
            CAPTURE(k);
            ReadList read("replace " + GUID_TEXT + rests[i] + "\nkeep " + GUID_TEXT);
            REQUIRE(read.list.lines.size() == 2);
            read.list.lines[0].file = uFromUtf8(names[k]);
            const ReadList again(textOf(writeChangeList(read.list)));
            CHECK(ReadList::linesOf(again.problems) == "1 ");
            REQUIRE(again.list.lines.size() == 1);
            CHECK(again.list.lines[0].kind == ChangeKinds::Keep);
        }
    }
}

TEST_CASE("What isn't a text, or too much of one, isn't read")
{
    const std::string wide =
        "\xFF\xFEr" + std::string(1, '\0') + "e" + std::string(1, '\0') + "\n" + std::string(1, '\0');
    const ReadList other(wide + wide);
    REQUIRE(ReadList::linesOf(other.problems) == "1 ");
    CHECK(holds(other.problems[0].text, "UTF-8"));
    CHECK(ReadList::linesOf(ReadList("remove \x01" + GUID_TEXT).problems) == "1 ");

    const std::string longest = "#" + std::string(0xFFFF, 'x');
    CHECK(ReadList(longest).problems.empty());
    CHECK(ReadList::linesOf(ReadList(longest + "x\nremove " + GUID_TEXT).problems) == "1 ");
    const std::string most(0xFFFF, '\n');
    CHECK(ReadList(most + "remove " + GUID_TEXT).list.lines.size() == 1);
    const ReadList more(most + "\nremove " + GUID_TEXT + "\nremove " + GUID_TEXT);
    CHECK(ReadList::linesOf(more.problems) == "65537 ");
    CHECK(more.list.lines.empty());
}

TEST_CASE("Patches are applied by the rules of the older versions")
{
    const struct {
        const char* body;
        bool isPattern;
        UINT32 offset;
        const char* find;
        const char* replace;
        UINT32 count; // 0 with a problem or without a match
        const char* expected;
        bool isRight;
    } cases[] = {
        { "abcabc", true, 0, "6263", "5859", 2, "aXYaXY", true },
        { "abcabc", true, 0, "6.63", "58", 2, "aXcaXc", true },
        { "abcabc", true, 0, "..63", "..59", 2, "abYabY", true },
        { "jJzZ", true, 0, "6A", "2.", 1, "*JzZ", true },
        { "jJzZ", true, 0, "4a", ".b", 1, "jKzZ", true },
        { "aaaa", true, 0, "6161", "62", 3, "bbba", true },      // The places are found before anything is written
        { "aXaX", true, 0, "6158", "615859", 0, "aXaX", false }, // The second place has too little behind it
        { "aXaXb", true, 0, "6158", "615859", 2, "aXaXY", true },
        { "abc", true, 0, "6162636465", "00", 0, "abc", true },
        { "", true, 0, "00", "00", 0, "", true },
        { "abc", false, 2, "", "58", 1, "abX", true },
        { "abc", false, 0, "", "58..5A", 1, "XbZ", true },
        { "abc", false, 3, "", "58", 0, "abc", false },
        { "abc", false, 2, "", "5859", 0, "abc", false },
        { "abc", false, 0xFFFFFFFF, "", "5859", 0, "abc", false },
        { "abc", false, 0, "", "585", 0, "abc", false },
        { "abc", false, 0, "", "5G", 0, "abc", false },
        { "abc", false, 0, "", "", 0, "abc", false },
        { "abc", true, 0, "616", "58", 0, "abc", false },
        { "abc", true, 0, "", "58", 0, "abc", false },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const BytePatch patch = { cases[i].isPattern, cases[i].offset, UString(cases[i].find),
                                  UString(cases[i].replace) };
        UByteArray body = toBytes(cases[i].body);
        UString problem;
        CHECK(applyPatch(body, patch, problem) == cases[i].count);
        CHECK(textOf(body) == cases[i].expected);
        CHECK(problem.isEmpty() == cases[i].isRight);
    }
}

TEST_CASE("A change begins with what it does, or with the GUID of a file to patch")
{
    const char* const words[] = { "replace",
                                  "insert",
                                  "remove",
                                  "keep",
                                  "8C8CE578-8A3D-4F1C-9935-896185C32DD3",
                                  "8c8ce578-8a3d-4f1c-9935-896185c32dd3" };
    for (size_t i = 0; i < sizeof(words) / sizeof(words[0]); i++) {
        CAPTURE(words[i]);
        CHECK(beginsChange(words[i]));
    }
    const char* const others[] = { "",
                                   "image",
                                   "Replace",
                                   "volume",
                                   "remove.txt",
                                   "8C8CE578-8A3D-4F1C-9935-896185C32DD",
                                   "8C8CE578.8A3D.4F1C.9935.896185C32DD3" };
    for (size_t i = 0; i < sizeof(others) / sizeof(others[0]); i++) {
        CAPTURE(others[i]);
        CHECK_FALSE(beginsChange(others[i]));
    }
}

TEST_SUITE_END();

}
