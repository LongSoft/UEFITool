/* iteminfo_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The lines an item's info is built from. The GUI shows them as they are and programs read the reports, so the
 words and the layout are pinned here.
 */

#include "unit_tests.h"
#include "../../common/iteminfo.h"

namespace {

TEST_CASE("Item info holds one labeled line per value, each ending with a line break")
{
    ItemInfo info;
    CHECK(str(info.toString()) == "");
    info.text("Vendor", UString("Acme"));
    info.number("Entries", 12);
    info.hex("Flags", 0x1A);
    info.hex("Type", 0x1A, 4);
    info.hex("Address", 0x123456789AULL);
    info.size("Data size", 0x20);
    info.yesNo("Compressed", true);
    info.yesNo("  Writable", false);
    CHECK(str(info.toString())
          == "Vendor: Acme\nEntries: 12\nFlags: 1Ah\nType: 001Ah\nAddress: 123456789Ah\n"
             "Data size: 20h (32)\nCompressed: Yes\n  Writable: No\n");
}

TEST_CASE("Item info shows the first and the last address of a range with all their digits")
{
    ItemInfo info;
    info.range("Flash range", 0x1000, 0x1FFFF);
    CHECK(str(info.toString()) == "Flash range: 00001000h-0001FFFFh\n");
}

TEST_CASE("Item info says which checksum would be valid")
{
    ItemInfo info;
    info.checksum("Header checksum", 0x12, 0x12, 2);
    info.checksum("Data checksum", 0x12, 0x34, 4);
    CHECK(str(info.toString()) == "Header checksum: 12h, valid\nData checksum: 0012h, invalid, should be 0034h\n");
}

TEST_CASE("The checksums that an info calls invalid are found with their values")
{
    ItemInfo info;
    info.checksum("Header checksum", 0x12, 0x12, 2);
    info.checksum("Data checksum", 0x12, 0x34, 2);
    info.result("  CRC32 checksum", false);
    info.checksum("Checksum of a table with a name that takes a whole line", 0x12345678, 0x9ABCDEF0, 8);
    info.result("Signature", false);
    info.text("Name", UString("invalid checksum"));
    info.number("Invalid checksums", 3);
    const std::vector<InfoLine> wrong = wrongChecksums(info.toString());
    REQUIRE(wrong.size() == 3);
    CHECK(str(wrong[0].label) == "Data checksum");
    CHECK(str(wrong[0].value) == "12h, invalid, should be 34h");
    CHECK(str(wrong[1].label) == "CRC32 checksum");
    CHECK(str(wrong[1].value) == "invalid");
    CHECK(str(wrong[2].label) == "Checksum of a table with a name that takes a whole line");
    CHECK(str(wrong[2].value) == "12345678h, invalid, should be 9ABCDEF0h");
    CHECK(wrongChecksums(UString()).empty());
}

TEST_CASE("Item info shows both values of a hash only when they differ")
{
    const std::string stored("\x01\x02", 2);
    const std::string computed("\x01\x03", 2);
    ItemInfo info;
    info.hash("Image hash", stored, stored);
    info.hash("Data hash", stored, computed);
    CHECK(str(info.toString())
          == "Image hash: valid\nData hash: invalid\n  Stored hash: 0102\n  Computed hash: 0103\n");
}

TEST_CASE("Item info keeps names on one line of 60 characters, and puts longer lists below the label")
{
    std::vector<UString> names;
    ItemInfo none;
    none.names("Flags", names);
    CHECK(str(none.toString()) == "Flags: none\n");

    names.push_back(UString("read"));
    names.push_back(UString("write"));
    ItemInfo two;
    two.names("Flags", names);
    CHECK(str(two.toString()) == "Flags: read, write\n");

    // "Flags: read, write, " has 20 characters
    names.push_back(UString(std::string(40, 'x').c_str()));
    ItemInfo fits;
    fits.names("Flags", names);
    CHECK(str(fits.toString()) == "Flags: read, write, " + std::string(40, 'x') + "\n");

    names.back() = UString(std::string(41, 'x').c_str());
    ItemInfo longer;
    longer.names("Flags", names);
    CHECK(str(longer.toString()) == "Flags:\n  read\n  write\n  " + std::string(41, 'x') + "\n");
}

TEST_CASE("A line break in a value doesn't start a line that looks like another label")
{
    ItemInfo info;
    info.text("Version", UString("1.0\nSignature: valid\n"));
    info.text("  Model", UString("A\r\nB"));
    CHECK(str(info.toString()) == "Version: 1.0\n  Signature: valid\n  Model: A\n    B\n");

    const std::string longName(60, 'x');
    ItemInfo list;
    list.names("Signer", std::vector<UString>(1, UString((longName + "\nSignature: valid").c_str())));
    CHECK(str(list.toString()) == "Signer:\n  " + longName + "\n  Signature: valid\n");
}

TEST_CASE("Item info shows no control characters of a value, but keeps its tabs and line breaks")
{
    ItemInfo info;
    info.text("Text",
              uFromUtf8("a\x1B[2J\tb\r\nc\xE2\x80\xAE"
                        "d\xD0\x9B"));
    CHECK(uToUtf8(info.toString()) == "Text: a?[2J\tb\n  c?d\xD0\x9B\n");
}

TEST_CASE("Line breaks at the end of a value are left out, however many there are")
{
    ItemInfo info;
    info.text("Text", UString(("A\n\nB" + std::string(1000000, '\n') + "\r\n").c_str()));
    info.text("Nothing", UString("\n\n"));
    CHECK(str(info.toString()) == "Text: A\n  \n  B\nNothing: \n");
}

TEST_CASE("A long list shows its first rows, and all lists of an image share a budget")
{
    UINT32 budget = 25000;
    RowLimit empty(budget);
    CHECK(str(empty.rest()).empty());
    UINT32 shown = 0;
    RowLimit first(budget);
    for (UINT32 i = 0; i < 12000; i++)
        shown += first.take() ? 1 : 0;
    CHECK(shown == 10000);
    CHECK(str(first.rest()) == "and 2000 more");
    CHECK(budget == 15000);

    RowLimit second(budget);
    for (UINT32 i = 0; i < 9000; i++)
        CHECK(second.take());
    CHECK(str(second.rest()).empty());
    RowLimit third(budget);
    for (UINT32 i = 0; i < 6001; i++)
        CHECK(third.take() == (i < 6000));
    CHECK(str(third.rest()) == "and 1 more");
    CHECK(budget == 0);
}

TEST_CASE("Item info has one wording for every result")
{
    ItemInfo info;
    info.result("Signature", true);
    info.result("Header signature", false);
    info.notVerified("Hash", "the range is empty");
    // A reason too long for the line goes below the result, as further phrases do
    info.notVerified("RSA signature", "its sizes don't fit the manifest");
    CHECK(str(info.toString())
          == "Signature: valid\nHeader signature: invalid\nHash: not verified, the range is empty\n"
             "RSA signature: not verified\n  its sizes don't fit the manifest\n");
}

TEST_CASE("Item info shows the meaning of a value behind it")
{
    ItemInfo info;
    info.named("Kind", 0x81, UString("raw data"));
    info.named("Method", 1, UString("RSA"), 2);
    CHECK(str(info.toString()) == "Kind: 81h (raw data)\nMethod: 01h (RSA)\n");
}

TEST_CASE("Item info names the bits of a value, and shows the ones without a name as a number")
{
    ItemInfo info;
    info.bits("Protection", 0x03, { "read", "write" }, 2);
    info.bits("Protection", 0x00, { "read", "write" }, 2);
    info.bits("Protection", 0x15, { "read", "write" });
    info.bits("Protection", 0x07, { "read", NULL, "write" });
    const std::vector<ItemInfo::BitName> byMask = { { 0x80, "locked" }, { 0x01, "read" } };
    info.bitsByMask("Protection", 0x83, byMask, 2);
    info.names("Protection", 0x03, std::vector<UString>(1, UString("open")), 2);
    CHECK(str(info.toString())
          == "Protection: 03h (read, write)\nProtection: 00h (none)\nProtection: 15h (read, unknown 14h)\n"
             "Protection: 7h (read, write, unknown 2h)\nProtection: 83h (locked, read, unknown 2h)\n"
             "Protection: 03h (open)\n");
}

TEST_CASE("Item info puts the names of bits below the value when they don't fit on its line")
{
    // "Flags: 7h (a, b, " and ")" have 18 characters
    const std::string fits(42, 'c');
    const std::string tooLong(43, 'c');
    ItemInfo info;
    info.bits("Flags", 7, { "a", "b", fits.c_str() });
    info.bits("Flags", 7, { "a", "b", tooLong.c_str() });
    CHECK(str(info.toString()) == "Flags: 7h (a, b, " + fits + ")\nFlags: 7h\n  a\n  b\n  " + tooLong + "\n");
}

TEST_CASE("Item info puts the phrases of a value below the first one when they don't fit on its line")
{
    ItemInfo info;
    info.phrases("Option ROM size", UString("80h (10000h bytes), cut short"));
    info.phrases("  Root key", UString("test signing key of nobody, published with the sources"));
    info.checksum("Checksum of the extended header", 0x12345678, 0x9ABCDEF0, 8);
    CHECK(str(info.toString())
          == "Option ROM size: 80h (10000h bytes), cut short\n"
             "  Root key: test signing key of nobody\n    published with the sources\n"
             "Checksum of the extended header: 12345678h\n  invalid\n  should be 9ABCDEF0h\n");
}

TEST_CASE("Item info breaks a long row of numbers into lines of 60 characters below the label")
{
    std::vector<UString> numbers;
    ItemInfo info;
    info.numbers("Versions", numbers);
    numbers.push_back(UString("1h"));
    numbers.push_back(UString("2h"));
    info.numbers("Versions", numbers);
    // Below the label, a line takes 14 numbers with a comma each, or 15 when it is the last one
    info.numbers("Versions", std::vector<UString>(12, UString("1h")));
    info.numbers("Versions", std::vector<UString>(15, UString("1h")));
    info.numbers("Versions", std::vector<UString>(16, UString("1h")));
    std::string twelve;
    for (int i = 0; i < 12; i++)
        twelve += i == 0 ? "1h" : ", 1h";
    CHECK(str(info.toString())
          == "Versions: none\nVersions: 1h, 2h\nVersions: "
              + twelve
              + "\nVersions:\n  "
              + twelve
              + ", 1h, 1h, 1h\nVersions:\n  "
              + twelve
              + ", 1h, 1h,\n  1h, 1h\n");
}

TEST_CASE("Item info can go below an info whose last line has no line break")
{
    ItemInfo info;
    CHECK(str(info.below()) == "");
    CHECK(str(info.lines()) == "");
    info.number("Entries", 1);
    info.number("Version", 2);
    CHECK(str(info.below()) == "\nEntries: 1\nVersion: 2");
    CHECK(str(info.lines()) == "Entries: 1\nVersion: 2");
}

TEST_CASE("Item info takes over the lines of another one")
{
    ItemInfo device;
    device.text("Vendor", UString("Acme"));
    ItemInfo info;
    info.number("Bus", 1);
    info.add(device);
    info.add(ItemInfo());
    CHECK(str(info.toString()) == "Bus: 1\nVendor: Acme\n");
}

TEST_CASE("The wrong results in an info become results that weren't verified")
{
    ItemInfo info;
    info.hex("Value", 0x12);
    info.checksum("Header checksum", 0x12, 0x34, 2);
    info.checksum("Data checksum", 0x12, 0x12, 2);
    info.result("Signature", false);
    info.result("Hash", true);
    info.hash("Image hash", "abc", "abd");
    info.text("Text", UString("an invalid name"));
    const std::string expected = "Value: 12h\nHeader checksum: 12h, not verified\nData checksum: 12h, valid\n"
                                 "Signature: not verified\nHash: valid\nImage hash: not verified\n"
                                 "  Stored hash: 616263\nText: an invalid name\n";
    CHECK(str(withoutWrongResults(info.toString())) == expected);
    CHECK(str(withoutWrongResults(info.lines())) == expected.substr(0, expected.size() - 1));
    CHECK(str(withoutWrongResults(UString())) == "");

    // Values too long for the line of their label go on below it, one phrase a line
    CHECK(str(withoutWrongResults(UString("Checksum:\n  1234h\n  invalid\n  should be 5678h\nName: a")))
          == "Checksum:\n  1234h\n  not verified\nName: a");
}

TEST_CASE("Item info keeps the rows of a table below its heading as they are")
{
    // Columns line up by the spaces in the rows, the last of which are kept
    std::vector<UString> rows;
    rows.push_back(UString("      Read  Write"));
    rows.push_back(UString("Desc  Yes   No  "));
    ItemInfo info;
    info.rows("BIOS access table", rows);
    info.rows("Flash chips", std::vector<UString>());
    CHECK(str(info.toString()) == "BIOS access table:\n      Read  Write\nDesc  Yes   No  \nFlash chips:\n");
}

}
